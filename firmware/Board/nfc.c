// SPDX-License-Identifier: MPL-2.0
/**
 * ST25DV04KC configuration and user memory, through the CubeMX NFC7 BSP.
 */
#include "nfc.h"

#include <string.h>

#include "custom_nfc07a1_nfctag.h"
#include "nfc_tag.h"
#include "st25dvxxkc_conf.h"
#include "st25dvxxkc_reg.h"

#define NFC_INSTANCE  CUSTOM_NFCTAG_INSTANCE
#define AREA_BYTES    32U /* ENDAi granularity */

static NfcStatus_t OpenSession(void)
{
  const ST25DVxxKC_PASSWD_t factory_password = { 0U, 0U }; /* only the MCU reaches I2C */
  ST25DVxxKC_I2CSSO_STATUS_E session = ST25DVXXKC_SESSION_CLOSED;

  if (CUSTOM_NFCTAG_Init(NFC_INSTANCE) != NFCTAG_OK)
  {
    return NFC_NO_ANSWER;
  }
  /* ES0617 1.4.1: writes to 0900h always carry the password bytes. The status read below is a
   * random read, which also resets the address pointer. */
  if ((CUSTOM_NFCTAG_PresentI2CPassword(NFC_INSTANCE, factory_password) != NFCTAG_OK) ||
      (CUSTOM_NFCTAG_ReadI2CSecuritySession_Dyn(NFC_INSTANCE, &session) != NFCTAG_OK) ||
      (session != ST25DVXXKC_SESSION_OPEN))
  {
    return NFC_SESSION_FAILED;
  }
  return NFC_OK;
}

bool Nfc_Probe(void)
{
  uint8_t ic_ref = 0U;

  /* The driver reads IC_REF only on its first successful start, so it is read here each time */
  return (CUSTOM_NFCTAG_Init(NFC_INSTANCE) == NFCTAG_OK) &&
         (CUSTOM_NFCTAG_ReadID(NFC_INSTANCE, &ic_ref) == NFCTAG_OK) &&
         (ic_ref == I_AM_ST25DV04KC);
}

uint32_t Nfc_MemSize(void)
{
  ST25DVxxKC_MEM_SIZE_t size;

  if ((CUSTOM_NFCTAG_Init(NFC_INSTANCE) != NFCTAG_OK) ||
      (CUSTOM_NFCTAG_ReadMemSize(NFC_INSTANCE, &size) != NFCTAG_OK))
  {
    return 0U;
  }
  return ((uint32_t)size.Mem_Size + 1U) * ((uint32_t)size.BlockSize + 1U);
}

static bool ReadRegister(uint16_t reg, uint8_t *value)
{
  return CUSTOM_NFCTAG_ReadRegister(NFC_INSTANCE, value, reg, 1U) == NFCTAG_OK;
}

/* Sets the bits `mask` of a system configuration register to `wanted` and reads them back; only if
 * they differ, as the register is EEPROM. Not through the driver's functions for each setting:
 * ST25DVxxKC_ReadRFZxSS() in X-CUBE-NFC7 2.0.0 decodes the RW protection field with the password
 * field's mask, so it cannot verify that one. */
static bool SetRegister(uint16_t reg, uint8_t mask, uint8_t wanted, bool *changed)
{
  uint8_t value;

  if (!ReadRegister(reg, &value))
  {
    return false;
  }
  if ((value & mask) == wanted)
  {
    return true;
  }
  *changed = true;
  value = (uint8_t)((value & (uint8_t)~mask) | wanted);
  return (CUSTOM_NFCTAG_WriteRegister(NFC_INSTANCE, &value, reg, 1U) == NFCTAG_OK) &&
         ReadRegister(reg, &value) && ((value & mask) == wanted);
}

static bool EnergyHarvestingOff(bool *changed)
{
  ST25DVxxKC_EN_STATUS_E enabled;

  if (!SetRegister(ST25DVXXKC_EH_MODE_REG, ST25DVXXKC_EH_MODE_MASK,
                   (uint8_t)ST25DVXXKC_EH_ON_DEMAND, changed))
  {
    return false;
  }
  /* Dynamic enable, in case it was set since power-up */
  if (CUSTOM_NFCTAG_GetEHENMode_Dyn(NFC_INSTANCE, &enabled) != NFCTAG_OK)
  {
    return false;
  }
  if (enabled != ST25DVXXKC_DISABLE)
  {
    *changed = true;
    return CUSTOM_NFCTAG_ResetEHENMode_Dyn(NFC_INSTANCE) == NFCTAG_OK;
  }
  return true;
}

static bool SingleArea(bool *changed)
{
  uint32_t mem_size = Nfc_MemSize();
  uint8_t end_max;
  bool single = true;

  if (mem_size < AREA_BYTES)
  {
    return false;
  }
  end_max = (uint8_t)((mem_size / AREA_BYTES) - 1U);

  for (uint32_t zone = ST25DVXXKC_ZONE_END1; zone <= ST25DVXXKC_ZONE_END3; zone++)
  {
    uint8_t end;

    if (CUSTOM_NFCTAG_ReadEndZonex(NFC_INSTANCE, (ST25DVxxKC_END_ZONE_E)zone, &end) != NFCTAG_OK)
    {
      return false;
    }
    single = single && (end == end_max);
  }
  if (!single)
  {
    /* ST's driver sets all area ends to the end of user memory, in the order the tag requires */
    *changed = true;
    if (CUSTOM_NFCTAG_InitEndZone(NFC_INSTANCE) != NFCTAG_OK)
    {
      return false;
    }
  }
  return true;
}

/* Area 1: read always, write never; no RF password opens a session for it */
static bool ReadOnlyOverRf(bool *changed)
{
  const uint8_t wanted =
    (uint8_t)(((uint8_t)ST25DVXXKC_READWRITE_PROT << ST25DVXXKC_RFA1SS_RWPROT_SHIFT) |
              ((uint8_t)ST25DVXXKC_NOT_PROTECTED << ST25DVXXKC_RFA1SS_PWDCTRL_SHIFT));

  return SetRegister(ST25DVXXKC_RFA1SS_REG, ST25DVXXKC_RFA1SS_ALL_MASK, wanted, changed);
}

static bool MailboxMode(bool *changed)
{
  return SetRegister(ST25DVXXKC_FTM_REG, ST25DVXXKC_FTM_MBMODE_MASK, ST25DVXXKC_FTM_MBMODE_MASK,
                     changed);
}

static bool GpoOnRfMessage(bool *changed)
{
  return SetRegister(ST25DVXXKC_GPO1_REG, ST25DVXXKC_GPO1_ALL_MASK,
                     ST25DVXXKC_GPO1_ENABLE_MASK | ST25DVXXKC_GPO1_RFPUTMSG_MASK, changed);
}

static bool RfConfigLocked(bool *changed)
{
  return SetRegister(ST25DVXXKC_LOCKCFG_REG, ST25DVXXKC_LOCKCFG_B0_MASK, ST25DVXXKC_LOCKCFG_B0_MASK,
                     changed);
}

NfcStatus_t Nfc_Configure(bool *changed)
{
  NfcStatus_t status = OpenSession();

  *changed = false;
  if (status != NFC_OK)
  {
    return status;
  }
  /* LOCK_CFG last: it locks the configuration against RF changes; I2C can still change it */
  if (!EnergyHarvestingOff(changed) || !SingleArea(changed) || !ReadOnlyOverRf(changed) ||
      !MailboxMode(changed) || !GpoOnRfMessage(changed) || !RfConfigLocked(changed))
  {
    return NFC_CONFIG_FAILED;
  }
  return NFC_OK;
}

/* Writes user memory and reads it back into `actual`, which has room for `len` bytes. The tag
 * refuses writes while the mailbox is enabled, and MB_EN survives an MCU reset: the operational
 * firmware leaves it set. */
static NfcStatus_t WriteMemory(uint16_t at, const uint8_t *data, uint16_t len, uint8_t *actual)
{
  if ((CUSTOM_NFCTAG_ResetMBEN_Dyn(NFC_INSTANCE) != NFCTAG_OK) ||
      (CUSTOM_NFCTAG_WriteData(NFC_INSTANCE, data, at, len) != NFCTAG_OK))
  {
    return NFC_WRITE_FAILED;
  }
  if ((CUSTOM_NFCTAG_ReadData(NFC_INSTANCE, actual, at, len) != NFCTAG_OK) ||
      (memcmp(actual, data, len) != 0))
  {
    return NFC_VERIFY_FAILED;
  }
  return NFC_OK;
}

NfcStatus_t Nfc_WriteTag(const uint8_t *tag, size_t len, bool *changed)
{
  uint8_t actual[NFC_TAG_MAX_LEN];

  *changed = false;
  if (len > sizeof(actual))
  {
    return NFC_WRITE_FAILED;
  }
  if (CUSTOM_NFCTAG_Init(NFC_INSTANCE) != NFCTAG_OK)
  {
    return NFC_NO_ANSWER;
  }
  if (CUSTOM_NFCTAG_ReadData(NFC_INSTANCE, actual, 0U, (uint16_t)len) != NFCTAG_OK)
  {
    return NFC_VERIFY_FAILED;
  }
  if (memcmp(actual, tag, len) == 0)
  {
    return NFC_OK;
  }

  *changed = true;
  return WriteMemory(0U, tag, (uint16_t)len, actual);
}

NfcStatus_t Nfc_WriteRecord(const char *prefix, const char *text, size_t text_len, bool *changed)
{
  uint8_t tag[NFC_TAG_MAX_LEN];
  size_t offset;

  *changed = false;
  if (CUSTOM_NFCTAG_Init(NFC_INSTANCE) != NFCTAG_OK)
  {
    return NFC_NO_ANSWER;
  }
  if (CUSTOM_NFCTAG_ReadData(NFC_INSTANCE, tag, 0U, (uint16_t)sizeof(tag)) != NFCTAG_OK)
  {
    return NFC_VERIFY_FAILED;
  }
  if (!NfcTag_FindRecord(tag, sizeof(tag), prefix, text_len, &offset))
  {
    return NFC_NO_RECORD;
  }
  if (memcmp(&tag[offset], text, text_len) == 0)
  {
    return NFC_OK;
  }

  *changed = true;
  return WriteMemory((uint16_t)offset, (const uint8_t *)text, (uint16_t)text_len, tag);
}

NfcStatus_t Nfc_MailboxEnable(void)
{
  NfcStatus_t status = OpenSession();
  uint8_t ctrl;
  bool changed = false;

  if (status != NFC_OK)
  {
    return status;
  }
  if (!MailboxMode(&changed) || !GpoOnRfMessage(&changed) ||
      (CUSTOM_NFCTAG_SetMBEN_Dyn(NFC_INSTANCE) != NFCTAG_OK) ||
      !Nfc_MailboxControl(&ctrl) || ((ctrl & NFC_MB_EN) == 0U))
  {
    return NFC_CONFIG_FAILED;
  }
  return NFC_OK;
}

void Nfc_OnGpo(void (*callback)(void))
{
  /* main.c configures PA1 for the falling edge; EXTI1_IRQHandler serves the BSP's handle */
  (void)HAL_EXTI_GetHandle(&H_EXTI_1, ST25DVXXKC_INT_PIN_GPO_EXTI_LINE);
  (void)HAL_EXTI_RegisterCallback(&H_EXTI_1, HAL_EXTI_COMMON_CB_ID, callback);
}

bool Nfc_MailboxDisable(void)
{
  return (CUSTOM_NFCTAG_Init(NFC_INSTANCE) == NFCTAG_OK) &&
         (CUSTOM_NFCTAG_ResetMBEN_Dyn(NFC_INSTANCE) == NFCTAG_OK);
}

bool Nfc_MailboxControl(uint8_t *ctrl)
{
  return CUSTOM_NFCTAG_ReadMailboxRegister(NFC_INSTANCE, ctrl, ST25DVXXKC_MB_CTRL_DYN_REG, 1U) ==
         NFCTAG_OK;
}

bool Nfc_MailboxRead(uint8_t *data, uint16_t *len)
{
  uint8_t mb_len; /* length - 1 */

  if (CUSTOM_NFCTAG_ReadMBLength_Dyn(NFC_INSTANCE, &mb_len) != NFCTAG_OK)
  {
    return false;
  }
  *len = (uint16_t)mb_len + 1U;
  return CUSTOM_NFCTAG_ReadMailboxData(NFC_INSTANCE, data, 0U, *len) == NFCTAG_OK;
}

bool Nfc_MailboxWrite(const uint8_t *data, uint16_t len)
{
  return (len >= 1U) && (len <= NFC_MB_SIZE) &&
         (CUSTOM_NFCTAG_WriteMailboxData(NFC_INSTANCE, data, len) == NFCTAG_OK);
}

const char *Nfc_StatusText(NfcStatus_t status)
{
  switch (status)
  {
    case NFC_OK:             return "ok";
    case NFC_NO_ANSWER:      return "no answer";
    case NFC_SESSION_FAILED: return "I2C security session failed";
    case NFC_CONFIG_FAILED:  return "configuration failed";
    case NFC_WRITE_FAILED:   return "memory write failed";
    case NFC_VERIFY_FAILED:  return "memory read-back mismatch";
    case NFC_NO_RECORD:      return "no such record";
    default:                 return "unknown";
  }
}
