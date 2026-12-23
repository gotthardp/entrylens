// SPDX-License-Identifier: MPL-2.0
/**
 * P25Q40SH SPI NOR flash driver (hardware DESIGN.md Section 4.5), on SPI1 with software
 * chip select. Blocking; every operation has a timeout.
 */
#ifndef NOR_FLASH_H
#define NOR_FLASH_H

#include <stddef.h>
#include <stdint.h>

#define NOR_SIZE        0x80000UL /* 512 KB */
#define NOR_SECTOR_SIZE 0x1000UL  /* erase unit */
#define NOR_PAGE_SIZE   0x100UL   /* program unit */

#define NOR_JEDEC_MANUFACTURER 0x85U /* Puya */
#define NOR_JEDEC_TYPE         0x60U
#define NOR_JEDEC_CAPACITY     0x13U /* 4 Mbit */

/* Not NOR_OK/NOR_ERROR: the HAL legacy header defines NOR_ERROR and NOR_TIMEOUT as macros. */
typedef enum
{
  NOR_STATUS_OK,
  NOR_STATUS_ERROR,   /* SPI error or invalid argument */
  NOR_STATUS_TIMEOUT, /* the flash stayed busy beyond its datasheet maximum */
} NorStatus_t;

/* Wakes the flash from deep power-down; harmless if it is in standby. */
NorStatus_t Nor_Init(void);

/* Reads the 3-byte JEDEC ID: manufacturer, memory type, capacity. */
NorStatus_t Nor_ReadJedecId(uint8_t id[3]);

NorStatus_t Nor_Read(uint32_t addr, uint8_t *data, size_t len);

/* Erases the 4 KB sector containing addr. */
NorStatus_t Nor_EraseSector(uint32_t addr);

/* Programs an erased area; splits the data at page boundaries. */
NorStatus_t Nor_Write(uint32_t addr, const uint8_t *data, size_t len);

#endif /* NOR_FLASH_H */
