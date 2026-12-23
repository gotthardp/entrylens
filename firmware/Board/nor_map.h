// SPDX-License-Identifier: MPL-2.0
/**
 * NOR flash layout (firmware DESIGN.md Section 2.2), shared by the setup and operational firmware.
 */
#ifndef NOR_MAP_H
#define NOR_MAP_H

#define NOR_CONFIG_ADDR      0x00000UL /* device configuration record, 4 KB */
#define NOR_TOF_IMAGE_ADDR   0x01000UL /* VL53L8CX image record, 124 KB */
#define NOR_FOTA_ADDR        0x20000UL /* FOTA staging, 384 KB */
#define NOR_FOTA_SIZE        0x60000UL

/* Sector the setup firmware uses for its erase/write/read-back check: the last FOTA sector */
#define NOR_TEST_SECTOR_ADDR (NOR_FOTA_ADDR + NOR_FOTA_SIZE - 0x1000UL)

#endif /* NOR_MAP_H */
