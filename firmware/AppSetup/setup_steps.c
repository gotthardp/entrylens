// SPDX-License-Identifier: MPL-2.0
/**
 * Setup firmware steps (DESIGN.md Section 2.1), in step order. Step 10, the LED result, is shown
 * by appsetup.c.
 */
#include "setup_steps.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "custom_bus.h"
#include "custom_nfc07a1_nfctag.h"
#include "device_config.h"
#include "main.h"
#include "nfc.h"
#include "nfc_tag.h"
#include "nor_flash.h"
#include "nor_map.h"
#include "rak_record.h"
#include "sys_app.h"
#include "tof.h"
#include "tof_image.h"

#define NEEDS(n) ((uint16_t)(1U << (n)))

/* The watchdog is refreshed only between steps, so every step must end well within its period:
 * 4096 x 256 LSI cycles (CubeMX IWDG settings), 32.8 s nominal, less with a fast LSI. */
#define WATCHDOG_MIN_PERIOD_MS 30000U

/* A step's time limit; fails to compile if it reaches the watchdog period. */
#define LIMIT_MS(ms) ((ms) + 0U * sizeof(char[((ms) < WATCHDOG_MIN_PERIOD_MS) ? 1 : -1]))

#define STM32WLE5_DEV_ID 0x497U

/* ST25DV04KC 7-bit I2C addresses, from ST's driver: user memory, and system area */
#define NFC_I2C_ADDR_USER  (ST25DVXXKC_ADDR_DATA_I2C >> 1)
#define NFC_I2C_ADDR_SYS   ((ST25DVXXKC_ADDR_DATA_I2C | ST25DVXXKC_ADDR_SYSTEMMEMORY_BIT_I2C) >> 1)

#define V5_MIN_MV          4750U
#define V5_MAX_MV          5250U
#define TOF_FRAME_TIMEOUT  1000U /* ms; the sensor ranges at 10 Hz */
#define TOF_MIN_VALID      60U   /* of 64 zones */

extern RNG_HandleTypeDef hrng;

/* --- Step 1 ----------------------------------------------------------------------------------- */

/* Step 1: device ID, revision ID and option bytes. */
static bool Step1_DeviceId(char *details, size_t size)
{
  uint32_t dev_id = HAL_GetDEVID();

  snprintf(details, size, "DEV 0x%03lX REV 0x%04lX OPTR 0x%08lX", (unsigned long)dev_id,
           (unsigned long)HAL_GetREVID(), (unsigned long)FLASH->OPTR);
  return dev_id == STM32WLE5_DEV_ID;
}

/* --- Step 2 ----------------------------------------------------------------------------------- */

/* Test pattern for the NOR check; varies within and between pages. */
static uint8_t NorPattern(uint32_t offset)
{
  return (uint8_t)(offset ^ (offset >> 8) ^ 0xA5U);
}

/* Checks that the test sector reads back as the pattern (pattern true) or blank (false). */
static const char *NorSectorVerify(bool pattern, uint32_t *offset)
{
  uint8_t page[NOR_PAGE_SIZE];

  for (*offset = 0U; *offset < NOR_SECTOR_SIZE; *offset += NOR_PAGE_SIZE)
  {
    if (Nor_Read(NOR_TEST_SECTOR_ADDR + *offset, page, sizeof(page)) != NOR_STATUS_OK)
    {
      return "read failed";
    }
    for (uint32_t i = 0U; i < sizeof(page); i++)
    {
      if (page[i] != (pattern ? NorPattern(*offset + i) : 0xFFU))
      {
        *offset += i;
        return pattern ? "read-back mismatch" : "not blank after erase";
      }
    }
  }
  return NULL;
}

/* Erases the test sector, writes the pattern and reads it back, then erases the sector again
 * and checks that it is blank, which proves that erase clears written data. Returns NULL on
 * success, otherwise what failed; *offset gives where. */
static const char *NorSectorCheck(uint32_t *offset)
{
  uint8_t page[NOR_PAGE_SIZE];
  const char *error;

  *offset = 0U;
  if (Nor_EraseSector(NOR_TEST_SECTOR_ADDR) != NOR_STATUS_OK)
  {
    return "erase failed";
  }
  for (*offset = 0U; *offset < NOR_SECTOR_SIZE; *offset += NOR_PAGE_SIZE)
  {
    for (uint32_t i = 0U; i < sizeof(page); i++)
    {
      page[i] = NorPattern(*offset + i);
    }
    if (Nor_Write(NOR_TEST_SECTOR_ADDR + *offset, page, sizeof(page)) != NOR_STATUS_OK)
    {
      return "write failed";
    }
  }
  error = NorSectorVerify(true, offset);
  if (error != NULL)
  {
    return error;
  }
  *offset = 0U;
  if (Nor_EraseSector(NOR_TEST_SECTOR_ADDR) != NOR_STATUS_OK)
  {
    return "erase failed";
  }
  return NorSectorVerify(false, offset);
}

/* Step 2: NOR JEDEC ID; erase, write and read back a sector of the FOTA staging area. */
static bool Step2_Nor(char *details, size_t size)
{
  uint8_t id[3] = { 0U, 0U, 0U };
  uint32_t offset;
  const char *error;
  int len;

  if ((Nor_Init() != NOR_STATUS_OK) || (Nor_ReadJedecId(id) != NOR_STATUS_OK))
  {
    snprintf(details, size, "SPI error");
    return false;
  }
  len = snprintf(details, size, "ID %02X %02X %02X", id[0], id[1], id[2]);
  if ((id[0] != NOR_JEDEC_MANUFACTURER) || (id[1] != NOR_JEDEC_TYPE) ||
      (id[2] != NOR_JEDEC_CAPACITY))
  {
    return false;
  }

  error = NorSectorCheck(&offset);
  if (error != NULL)
  {
    snprintf(&details[len], size - (size_t)len, "; %s at 0x%05lX", error,
             (unsigned long)(NOR_TEST_SECTOR_ADDR + offset));
    return false;
  }
  return true;
}

/* --- Steps 3 and 8: I2C scans ----------------------------------------------------------------- */

/* I2C devices found by step 3, for step 8 to compare with; bit n = 7-bit address n */
typedef struct
{
  uint32_t bits[4];
} I2cSet_t;

static I2cSet_t step3_devices;

static void I2cSetAdd(I2cSet_t *set, uint8_t addr)
{
  set->bits[addr / 32U] |= 1UL << (addr % 32U);
}

static bool I2cSetHas(const I2cSet_t *set, uint8_t addr)
{
  return (set->bits[addr / 32U] & (1UL << (addr % 32U))) != 0U;
}

/* Scans I2C2 for 7-bit addresses 0x08-0x77 and lists the responding ones in details. */
static void I2cScan(I2cSet_t *found, char *details, size_t size)
{
  int len = snprintf(details, size, "found");

  memset(found, 0, sizeof(*found));
  for (uint8_t addr = 0x08U; addr < 0x78U; addr++)
  {
    if (BSP_I2C2_IsReady((uint16_t)(addr << 1), 1U) == BSP_ERROR_NONE)
    {
      I2cSetAdd(found, addr);
      if ((len > 0) && ((size_t)len < size))
      {
        len += snprintf(&details[len], size - (size_t)len, " %02X", addr);
      }
    }
  }
}

/* Step 3: I2C scan with the sensor rails off: the ST25DV answers, the VL53L8CX does not. */
static bool Step3_I2cRailsOff(char *details, size_t size)
{
  Board_SensorRailsOff();
  HAL_Delay(BOARD_RAILS_SETTLE_MS);
  I2cScan(&step3_devices, details, size);
  return I2cSetHas(&step3_devices, NFC_I2C_ADDR_USER) &&
         I2cSetHas(&step3_devices, NFC_I2C_ADDR_SYS) && !I2cSetHas(&step3_devices, TOF_I2C_ADDR);
}

/* --- Step 4 ----------------------------------------------------------------------------------- */

/* Step 4: ST25DV IC_REF, through ST's driver (its start-up reads IC_REF too). */
static bool Step4_NfcIcRef(char *details, size_t size)
{
  uint8_t ic_ref = 0U;

  if ((CUSTOM_NFCTAG_Init(CUSTOM_NFCTAG_INSTANCE) != NFCTAG_OK) ||
      (CUSTOM_NFCTAG_ReadID(CUSTOM_NFCTAG_INSTANCE, &ic_ref) != NFCTAG_OK))
  {
    snprintf(details, size, "no answer or unknown IC");
    return false;
  }
  snprintf(details, size, "IC_REF 0x%02X", ic_ref);
  return ic_ref == I_AM_ST25DV04KC;
}

/* --- Step 5 ----------------------------------------------------------------------------------- */

/* Step 5: +5V through the ADC divider. */
static bool Step5_Supply(char *details, size_t size)
{
  uint32_t v5_mv;
  uint32_t vdda_mv;

#ifdef APPSETUP_INJECT_SLOW_STEP_5
  HAL_Delay(150U); /* beyond step 5's 100 ms limit */
#endif
  if (!Board_Read5V(&v5_mv, &vdda_mv))
  {
    snprintf(details, size, "ADC error");
    return false;
  }
  snprintf(details, size, "+5V %lu mV VDDA %lu mV", (unsigned long)v5_mv, (unsigned long)vdda_mv);
  return (v5_mv >= V5_MIN_MV) && (v5_mv <= V5_MAX_MV);
}

/* --- Step 6 ----------------------------------------------------------------------------------- */

#if defined(APPSETUP_INJECT_IMAGE_BEFORE_6) || defined(APPSETUP_INJECT_IMAGE_BEFORE_9)
/* Fault injection (cmake -DAPPSETUP_INJECT=...): clears one bit in the image record, well inside
 * the image, as a NOR bit error would. */
static void InjectImageError(void)
{
  uint32_t addr = NOR_TOF_IMAGE_ADDR + 0x200U;
  uint8_t value = 0U;

  while ((Nor_Read(addr, &value, 1U) == NOR_STATUS_OK) && (value == 0U))
  {
    addr++;
  }
  value &= (uint8_t)(value - 1U); /* clear the lowest set bit */
  (void)Nor_Write(addr, &value, 1U);
}
#endif

/* Device identity provided by step 6, for step 7 and the DEVEUI and KEY log lines */
static DeviceConfig_t identity;
static bool identity_valid;

const DeviceConfig_t *SetupSteps_Identity(void)
{
  return identity_valid ? &identity : NULL;
}

/* New identity: DevEUI from RAK's record, otherwise from UID64 the way ST's LoRaWAN application
 * derives it; AppKey from the TRNG. */
static bool NewIdentity(DeviceConfig_t *config)
{
  if (RakRecord_GetDevEui((const uint8_t *)RAK_RECORD_ADDR, RAK_RECORD_SIZE, config->dev_eui))
  {
    config->dev_eui_source = DEVICE_CONFIG_SOURCE_RAK;
  }
  else
  {
    GetUniqueId(config->dev_eui);
    config->dev_eui_source = DEVICE_CONFIG_SOURCE_UID64;
  }

  for (uint32_t i = 0U; i < sizeof(config->app_key); i += 4U)
  {
    uint32_t random;

    if (HAL_RNG_GenerateRandomNumber(&hrng, &random) != HAL_OK)
    {
      return false;
    }
    config->app_key[i] = (uint8_t)(random >> 24);
    config->app_key[i + 1U] = (uint8_t)(random >> 16);
    config->app_key[i + 2U] = (uint8_t)(random >> 8);
    config->app_key[i + 3U] = (uint8_t)random;
  }
  return true;
}

/* Device configuration record: a valid record is kept, with its DevEUI and AppKey; otherwise a
 * new identity is written. Returns NULL on success. */
static const char *ProvideConfigRecord(bool *written)
{
  NorRecordStatus_t status = DeviceConfig_Read(&identity);

  *written = false;
  if (status == NOR_RECORD_IO_ERROR)
  {
    return "config record NOR error";
  }
  if (status != NOR_RECORD_OK)
  {
    *written = true;
    if (!NewIdentity(&identity))
    {
      return "RNG error";
    }
    if (DeviceConfig_Write(&identity) != NOR_RECORD_OK)
    {
      return "config record write failed";
    }
  }
  identity_valid = true;
  return NULL;
}

/* Step 6: NOR records (DESIGN.md Section 2.2). */
static bool Step6_NorRecords(char *details, size_t size)
{
  bool image_written;
  bool config_written = false;
  const char *error = NULL;
  TofStatus_t status;

#ifdef APPSETUP_INJECT_IMAGE_BEFORE_6
  InjectImageError();
#endif
  status = Tof_WriteImageRecord(&image_written);
  if (status != TOF_OK)
  {
    error = Tof_StatusText(status);
  }
  else
  {
    error = ProvideConfigRecord(&config_written);
  }
  if (error != NULL)
  {
    snprintf(details, size, "%s", error);
    return false;
  }
  snprintf(details, size, "image %s %s, config %s", Tof_UldVersion,
           image_written ? "written" : "kept", config_written ? "written" : "kept");
  return true;
}

/* --- Step 7 ----------------------------------------------------------------------------------- */

/* Step 7: NFC configuration and the NDEF message (DESIGN.md Section 2.3): the TR005 record with
 * step 6's DevEUI, and the version records blank, for the bootloader and firmware to fill. */
static bool Step7_Nfc(char *details, size_t size)
{
  const DeviceConfig_t *config = SetupSteps_Identity();
  char text[TR005_MAX_LEN] = "";
  uint8_t tag[NFC_TAG_MAX_LEN];
  size_t tag_len = 0U;
  bool config_changed = false;
  bool tag_changed = false;
  NfcStatus_t status = Nfc_Configure(&config_changed);

  if (status == NFC_OK)
  {
    if (config != NULL)
    {
      (void)Tr005_Format(config->dev_eui, text, sizeof(text)); /* for the log */
      tag_len = NfcTag_BuildDevice(config->dev_eui, NULL, Nfc_MemSize(), tag, sizeof(tag));
    }
    if (tag_len == 0U)
    {
      snprintf(details, size, "record does not fit");
      return false;
    }
    status = Nfc_WriteTag(tag, tag_len, &tag_changed);
  }
  if (status != NFC_OK)
  {
    snprintf(details, size, "%s", Nfc_StatusText(status));
    return false;
  }
  snprintf(details, size, "config %s, record %s %s", config_changed ? "written" : "kept",
           tag_changed ? "written" : "kept", text);
  return true;
}

/* --- Step 8 ----------------------------------------------------------------------------------- */

/* Step 8: sensor rails on (+3V3_TOF, then +1V8); the scan must show step 3's devices plus the
 * VL53L8CX. */
static bool Step8_SensorRails(char *details, size_t size)
{
  I2cSet_t found;
  I2cSet_t expected = step3_devices;

  I2cSetAdd(&expected, TOF_I2C_ADDR);
#ifndef APPSETUP_INJECT_RAILS_OFF
  Board_SensorRailsOn();
#endif
  HAL_Delay(BOARD_RAILS_SETTLE_MS);
  I2cScan(&found, details, size);
  return memcmp(&found, &expected, sizeof(found)) == 0;
}

/* --- Step 9 ----------------------------------------------------------------------------------- */

/* Step 9: start the VL53L8CX with the NOR image and range one 8x8 frame. */
static bool Step9_Tof(char *details, size_t size)
{
  static TofFrame_t frame;
  int16_t valid[TOF_ZONES];
  uint32_t count = 0U;
  int32_t median;
  bool distance_ok = true;
  TofStatus_t status;

#ifdef APPSETUP_INJECT_IMAGE_BEFORE_9
  InjectImageError();
#endif
  status = Tof_Init();
  if (status == TOF_OK)
  {
    status = Tof_ReadFrame(&frame, TOF_FRAME_TIMEOUT);
  }
  if (status != TOF_OK)
  {
    snprintf(details, size, "%s", Tof_StatusText(status));
    return false;
  }

  /* Valid zones, sorted by distance (insertion sort) for the median */
  for (uint32_t zone = 0U; zone < TOF_ZONES; zone++)
  {
    if ((frame.targets[zone] > 0U) && Tof_TargetValid(frame.status[zone][0]))
    {
      uint32_t i = count++;

      while ((i > 0U) && (valid[i - 1U] > frame.distance_mm[zone][0]))
      {
        valid[i] = valid[i - 1U];
        i--;
      }
      valid[i] = frame.distance_mm[zone][0];
    }
  }
  median = (count > 0U) ? valid[count / 2U] : 0;

#if APPSETUP_TARGET_MM > 0
  snprintf(details, size, "valid %lu median %ld mm target %d mm", (unsigned long)count,
           (long)median, APPSETUP_TARGET_MM);
  /* within 10 % of the target */
  distance_ok = (10 * labs(median - APPSETUP_TARGET_MM)) <= APPSETUP_TARGET_MM;
#else
  snprintf(details, size, "valid %lu median %ld mm target not checked", (unsigned long)count,
           (long)median);
#endif
  return (count >= TOF_MIN_VALID) && distance_ok;
}

/* --- Step table ------------------------------------------------------------------------------- */

const SetupStep_t setup_steps[] = {
  { 1, 0,                   LIMIT_MS(100U),   Step1_DeviceId },
  { 2, 0,                   LIMIT_MS(2000U),  Step2_Nor },
  { 3, 0,                   LIMIT_MS(500U),   Step3_I2cRailsOff },
  { 4, NEEDS(3),            LIMIT_MS(100U),   Step4_NfcIcRef },
  { 5, 0,                   LIMIT_MS(100U),   Step5_Supply },
  { 6, NEEDS(2),            LIMIT_MS(15000U), Step6_NorRecords },
  { 7, NEEDS(4) | NEEDS(6), LIMIT_MS(2000U),  Step7_Nfc },
  { 8, NEEDS(3),            LIMIT_MS(500U),   Step8_SensorRails },
  { 9, NEEDS(6) | NEEDS(8), LIMIT_MS(5000U),  Step9_Tof },
};

const size_t setup_step_count = sizeof(setup_steps) / sizeof(setup_steps[0]);
