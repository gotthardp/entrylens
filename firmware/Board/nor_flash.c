// SPDX-License-Identifier: MPL-2.0
/**
 * P25Q40SH SPI NOR flash driver. Timings from the P25Q40SH datasheet V1.9.
 */
#include "nor_flash.h"

#include "board.h"
#include "main.h"

#define CMD_WRITE_ENABLE   0x06U
#define CMD_READ_STATUS    0x05U
#define CMD_READ_DATA      0x03U /* up to 55 MHz; SPI1 runs at 24 MHz */
#define CMD_PAGE_PROGRAM   0x02U
#define CMD_SECTOR_ERASE   0x20U
#define CMD_READ_JEDEC_ID  0x9FU
#define CMD_RELEASE_DP     0xABU

#define STATUS_WIP 0x01U /* write in progress */
#define STATUS_WEL 0x02U /* write enable latch */

#define SPI_TIMEOUT_MS     10U
#define PROGRAM_TIMEOUT_MS 10U  /* tPP max 3 ms */
#define ERASE_TIMEOUT_MS   100U /* tSE max 30 ms */

extern SPI_HandleTypeDef hspi1;

static void Select(void)
{
  HAL_GPIO_WritePin(SPI_CS_GPIO_Port, SPI_CS_Pin, GPIO_PIN_RESET);
}

static void Deselect(void)
{
  HAL_GPIO_WritePin(SPI_CS_GPIO_Port, SPI_CS_Pin, GPIO_PIN_SET);
}

/* Sends a command with an optional 24-bit address, then writes tx or reads rx (or neither). */
static NorStatus_t Transfer(uint8_t cmd, const uint32_t *addr, const uint8_t *tx, uint8_t *rx,
                            size_t len)
{
  uint8_t header[4] = { cmd, 0U, 0U, 0U };
  uint16_t header_len = 1U;
  HAL_StatusTypeDef hal;

  if (addr != NULL)
  {
    header[1] = (uint8_t)(*addr >> 16);
    header[2] = (uint8_t)(*addr >> 8);
    header[3] = (uint8_t)*addr;
    header_len = 4U;
  }

  Select();
  hal = HAL_SPI_Transmit(&hspi1, header, header_len, SPI_TIMEOUT_MS);
  while ((hal == HAL_OK) && (len > 0U))
  {
    uint16_t chunk = (len > 0xFFFFU) ? 0xFFFFU : (uint16_t)len;

    if (tx != NULL)
    {
      hal = HAL_SPI_Transmit(&hspi1, (uint8_t *)tx, chunk, SPI_TIMEOUT_MS + chunk / 1000U);
      tx += chunk;
    }
    else
    {
      hal = HAL_SPI_Receive(&hspi1, rx, chunk, SPI_TIMEOUT_MS + chunk / 1000U);
      rx += chunk;
    }
    len -= chunk;
  }
  Deselect();

  return (hal == HAL_OK) ? NOR_STATUS_OK : NOR_STATUS_ERROR;
}

static NorStatus_t WaitReady(uint32_t timeout_ms)
{
  uint32_t start = HAL_GetTick();
  uint8_t status;

  do
  {
    if (Transfer(CMD_READ_STATUS, NULL, NULL, &status, 1U) != NOR_STATUS_OK)
    {
      return NOR_STATUS_ERROR;
    }
    if ((status & STATUS_WIP) == 0U)
    {
      return NOR_STATUS_OK;
    }
  } while (Board_ElapsedMs(start) <= timeout_ms);

  return NOR_STATUS_TIMEOUT;
}

static NorStatus_t WriteEnable(void)
{
  uint8_t status;

  if ((Transfer(CMD_WRITE_ENABLE, NULL, NULL, NULL, 0U) != NOR_STATUS_OK) ||
      (Transfer(CMD_READ_STATUS, NULL, NULL, &status, 1U) != NOR_STATUS_OK))
  {
    return NOR_STATUS_ERROR;
  }
  return ((status & STATUS_WEL) != 0U) ? NOR_STATUS_OK : NOR_STATUS_ERROR;
}

NorStatus_t Nor_Init(void)
{
  NorStatus_t status = Transfer(CMD_RELEASE_DP, NULL, NULL, NULL, 0U);

  HAL_Delay(1U); /* tRES1 max 8 us */
  return status;
}

NorStatus_t Nor_ReadJedecId(uint8_t id[3])
{
  return Transfer(CMD_READ_JEDEC_ID, NULL, NULL, id, 3U);
}

NorStatus_t Nor_Read(uint32_t addr, uint8_t *data, size_t len)
{
  if ((addr + len) > NOR_SIZE)
  {
    return NOR_STATUS_ERROR;
  }
  return Transfer(CMD_READ_DATA, &addr, NULL, data, len);
}

NorStatus_t Nor_EraseSector(uint32_t addr)
{
  NorStatus_t status;

  if (addr >= NOR_SIZE)
  {
    return NOR_STATUS_ERROR;
  }
  addr &= ~(NOR_SECTOR_SIZE - 1U);

  status = WriteEnable();
  if (status == NOR_STATUS_OK)
  {
    status = Transfer(CMD_SECTOR_ERASE, &addr, NULL, NULL, 0U);
  }
  if (status == NOR_STATUS_OK)
  {
    status = WaitReady(ERASE_TIMEOUT_MS);
  }
  return status;
}

NorStatus_t Nor_Write(uint32_t addr, const uint8_t *data, size_t len)
{
  NorStatus_t status = ((addr + len) <= NOR_SIZE) ? NOR_STATUS_OK : NOR_STATUS_ERROR;

  while ((status == NOR_STATUS_OK) && (len > 0U))
  {
    size_t room = NOR_PAGE_SIZE - (addr % NOR_PAGE_SIZE);
    size_t chunk = (len < room) ? len : room;

    status = WriteEnable();
    if (status == NOR_STATUS_OK)
    {
      status = Transfer(CMD_PAGE_PROGRAM, &addr, data, NULL, chunk);
    }
    if (status == NOR_STATUS_OK)
    {
      status = WaitReady(PROGRAM_TIMEOUT_MS);
    }
    addr += chunk;
    data += chunk;
    len -= chunk;
  }
  return status;
}
