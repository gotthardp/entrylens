// SPDX-License-Identifier: MPL-2.0
/**
 * The NOR flash for the host tests (nor_flash.h): 512 KB in RAM, erased to 0xFF; programming
 * only clears bits, as on the chip. FakeNor_FailErase makes the next erase fail.
 */
#include <stdbool.h>
#include <string.h>

#include "fake_nor.h"
#include "nor_flash.h"

uint8_t fake_nor[NOR_SIZE];
static bool fail_erase;

void FakeNor_Reset(void)
{
  memset(fake_nor, 0xFF, sizeof(fake_nor));
  fail_erase = false;
}

void FakeNor_FailErase(void)
{
  fail_erase = true;
}

NorStatus_t Nor_Init(void)
{
  return NOR_STATUS_OK;
}

NorStatus_t Nor_Read(uint32_t addr, uint8_t *data, size_t len)
{
  if ((addr > NOR_SIZE) || (len > (NOR_SIZE - addr)))
  {
    return NOR_STATUS_ERROR;
  }
  memcpy(data, &fake_nor[addr], len);
  return NOR_STATUS_OK;
}

NorStatus_t Nor_EraseSector(uint32_t addr)
{
  if ((addr >= NOR_SIZE) || fail_erase)
  {
    fail_erase = false;
    return NOR_STATUS_ERROR;
  }
  memset(&fake_nor[addr & ~(NOR_SECTOR_SIZE - 1U)], 0xFF, NOR_SECTOR_SIZE);
  return NOR_STATUS_OK;
}

NorStatus_t Nor_Write(uint32_t addr, const uint8_t *data, size_t len)
{
  if ((addr > NOR_SIZE) || (len > (NOR_SIZE - addr)))
  {
    return NOR_STATUS_ERROR;
  }
  for (size_t i = 0U; i < len; i++)
  {
    fake_nor[addr + i] &= data[i];
  }
  return NOR_STATUS_OK;
}
