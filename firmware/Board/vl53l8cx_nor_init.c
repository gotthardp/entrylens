// SPDX-License-Identifier: BSD-3-Clause
// Derived from ST's vl53l8cx_api.c (X-CUBE-TOF1);
// licence: cubemx/Drivers/BSP/Components/vl53l8cx/LICENSE.txt
/**
  *
  * Copyright (c) 2021 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */

/*
 * Entrylens: project copy of vl53l8cx_init() from ST's VL53L8CX ULD 2.0.0 (X-CUBE-TOF1 3.4.3,
 * cubemx/Drivers/BSP/Components/vl53l8cx/modules/vl53l8cx_api.c), with the static helpers it calls.
 * Everything is copied verbatim except the parts marked ENTRYLENS CHANGE: the function is
 * renamed vl53l8cx_init_streamed() and uploads the sensor image from read_image, so the 84 KB
 * image need not be in MCU flash (the STM32WLE5 also lacks the RAM to buffer it). After a ULD
 * update, compare this file with the new vl53l8cx_init().
 */

#include <stdlib.h>
#include <string.h>
#include "vl53l8cx_api.h"
#include "vl53l8cx_nor_init.h"

/* ENTRYLENS CHANGE: vl53l8cx_buffers.h defines its arrays, and vl53l8cx_api.c includes it too,
 * so this file renames them to get its own copies. The image copy is unused and removed by the
 * linker (--gc-sections). */
#define VL53L8CX_FIRMWARE              nor_init_firmware_unused
#define VL53L8CX_DEFAULT_CONFIGURATION nor_init_default_configuration
#define VL53L8CX_DEFAULT_XTALK         nor_init_default_xtalk
#define VL53L8CX_GET_NVM_CMD           nor_init_get_nvm_cmd
#include "vl53l8cx_buffers.h"

/* ENTRYLENS CHANGE: writes len bytes of the image, from image offset, into sensor page; the
 * sensor takes each chunk at its register address within the page. */
static uint8_t stream_firmware(
		VL53L8CX_Configuration		*p_dev,
		Vl53l8cxImageRead_t		read_image,
		uint8_t				page,
		uint32_t			offset,
		uint32_t			len)
{
	uint8_t status = VL53L8CX_WrByte(&(p_dev->platform), 0x7fff, page);
	uint32_t done = 0;

	while ((status == (uint8_t)0) && (done < len))
	{
		uint32_t chunk = len - done;

		if (chunk > (uint32_t)VL53L8CX_TEMPORARY_BUFFER_SIZE)
		{
			chunk = (uint32_t)VL53L8CX_TEMPORARY_BUFFER_SIZE;
		}
		if (read_image(offset + done, p_dev->temp_buffer, (uint16_t)chunk) != 0)
		{
			status |= VL53L8CX_STATUS_ERROR;
			break;
		}
		status |= VL53L8CX_WrMulti(&(p_dev->platform), (uint16_t)done,
				p_dev->temp_buffer, chunk);
		done += chunk;
	}
	return status;
}

/**
 * @brief Inner function, not available outside this file. This function is used
 * to wait for an answer from VL53L8CX sensor.
 */

static uint8_t _vl53l8cx_poll_for_answer(
		VL53L8CX_Configuration	*p_dev,
		uint8_t					size,
		uint8_t					pos,
		uint16_t				address,
		uint8_t					mask,
		uint8_t					expected_value)
{
	uint8_t status = VL53L8CX_STATUS_OK;
	uint8_t timeout = 0;

	do {
		status |= VL53L8CX_RdMulti(&(p_dev->platform), address,
				p_dev->temp_buffer, size);
		status |= VL53L8CX_WaitMs(&(p_dev->platform), 10);

		if(timeout >= (uint8_t)200)	/* 2s timeout */
		{
			status |= (uint8_t)VL53L8CX_STATUS_TIMEOUT_ERROR;
			break;
		}else if((size >= (uint8_t)4) 
                         && (p_dev->temp_buffer[2] >= (uint8_t)0x7f))
		{
			status |= VL53L8CX_MCU_ERROR;
			break;
		}
		else
		{
			timeout++;
		}
	}while ((p_dev->temp_buffer[pos] & mask) != expected_value);

	return status;
}

/*
 * Inner function, not available outside this file. This function is used to
 * wait for the MCU to boot.
 */
static uint8_t _vl53l8cx_poll_for_mcu_boot(
              VL53L8CX_Configuration      *p_dev)
{
   uint8_t go2_status0, go2_status1, status = VL53L8CX_STATUS_OK;
   uint16_t timeout = 0;

   do {
		status |= VL53L8CX_RdByte(&(p_dev->platform), 0x06, &go2_status0);
		if((go2_status0 & (uint8_t)0x80) != (uint8_t)0){
			status |= VL53L8CX_RdByte(&(p_dev->platform), 0x07, &go2_status1);
            if(go2_status1 & (uint8_t)0x01)
            {
            	status |= VL53L8CX_STATUS_OK;
    			break;
            }
		}
		(void)VL53L8CX_WaitMs(&(p_dev->platform), 1);
		timeout++;

		if((go2_status0 & (uint8_t)0x1) != (uint8_t)0){
			break;
		}
	}while (timeout < (uint16_t)500);

   return status;
}

/**
 * @brief Inner function, not available outside this file. This function is used
 * to set the offset data gathered from NVM.
 */

static uint8_t _vl53l8cx_send_offset_data(
		VL53L8CX_Configuration		*p_dev,
		uint8_t						resolution)
{
	uint8_t status = VL53L8CX_STATUS_OK;
	uint32_t signal_grid[64];
	int16_t range_grid[64];
	uint8_t dss_4x4[] = {0x0F, 0x04, 0x04, 0x00, 0x08, 0x10, 0x10, 0x07};
	uint8_t footer[] = {0x00, 0x00, 0x00, 0x0F, 0x03, 0x01, 0x01, 0xE4};
	int8_t i, j;
	uint16_t k;

	(void)memcpy(p_dev->temp_buffer,
               p_dev->offset_data, VL53L8CX_OFFSET_BUFFER_SIZE);

	/* Data extrapolation is required for 4X4 offset */
	if(resolution == (uint8_t)VL53L8CX_RESOLUTION_4X4){
		(void)memcpy(&(p_dev->temp_buffer[0x10]), dss_4x4, sizeof(dss_4x4));
		VL53L8CX_SwapBuffer(p_dev->temp_buffer, VL53L8CX_OFFSET_BUFFER_SIZE);
		(void)memcpy(signal_grid,&(p_dev->temp_buffer[0x3C]),
			sizeof(signal_grid));
		(void)memcpy(range_grid,&(p_dev->temp_buffer[0x140]),
			sizeof(range_grid));

		for (j = 0; j < (int8_t)4; j++)
		{
			for (i = 0; i < (int8_t)4 ; i++)
			{
				signal_grid[i+(4*j)] =
				(signal_grid[(2*i)+(16*j)+ (int8_t)0]
				+ signal_grid[(2*i)+(16*j)+(int8_t)1]
				+ signal_grid[(2*i)+(16*j)+(int8_t)8]
				+ signal_grid[(2*i)+(16*j)+(int8_t)9])
                                  /(uint32_t)4;
				range_grid[i+(4*j)] =
				(range_grid[(2*i)+(16*j)]
				+ range_grid[(2*i)+(16*j)+1]
				+ range_grid[(2*i)+(16*j)+8]
				+ range_grid[(2*i)+(16*j)+9])
                                  /(int16_t)4;
			}
		}
	    (void)memset(&range_grid[0x10], 0, (uint16_t)96);
	    (void)memset(&signal_grid[0x10], 0, (uint16_t)192);
            (void)memcpy(&(p_dev->temp_buffer[0x3C]),
		signal_grid, sizeof(signal_grid));
            (void)memcpy(&(p_dev->temp_buffer[0x140]),
		range_grid, sizeof(range_grid));
            VL53L8CX_SwapBuffer(p_dev->temp_buffer, VL53L8CX_OFFSET_BUFFER_SIZE);
	}

	for(k = 0; k < (VL53L8CX_OFFSET_BUFFER_SIZE - (uint16_t)4); k++)
	{
		p_dev->temp_buffer[k] = p_dev->temp_buffer[k + (uint16_t)8];
	}

	(void)memcpy(&(p_dev->temp_buffer[0x1E0]), footer, 8);
	status |= VL53L8CX_WrMulti(&(p_dev->platform), 0x2e18, p_dev->temp_buffer,
		VL53L8CX_OFFSET_BUFFER_SIZE);
	status |=_vl53l8cx_poll_for_answer(p_dev, 4, 1,
		VL53L8CX_UI_CMD_STATUS, 0xff, 0x03);

	return status;
}

/**
 * @brief Inner function, not available outside this file. This function is used
 * to set the Xtalk data from generic configuration, or user's calibration.
 */

static uint8_t _vl53l8cx_send_xtalk_data(
		VL53L8CX_Configuration		*p_dev,
		uint8_t				resolution)
{
	uint8_t status = VL53L8CX_STATUS_OK;
	uint8_t res4x4[] = {0x0F, 0x04, 0x04, 0x17, 0x08, 0x10, 0x10, 0x07};
	uint8_t dss_4x4[] = {0x00, 0x78, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08};
	uint8_t profile_4x4[] = {0xA0, 0xFC, 0x01, 0x00};
	uint32_t signal_grid[64];
	int8_t i, j;

	(void)memcpy(p_dev->temp_buffer, &(p_dev->xtalk_data[0]),
		VL53L8CX_XTALK_BUFFER_SIZE);

	/* Data extrapolation is required for 4X4 Xtalk */
	if(resolution == (uint8_t)VL53L8CX_RESOLUTION_4X4)
	{
		(void)memcpy(&(p_dev->temp_buffer[0x8]),
			res4x4, sizeof(res4x4));
		(void)memcpy(&(p_dev->temp_buffer[0x020]),
			dss_4x4, sizeof(dss_4x4));

		VL53L8CX_SwapBuffer(p_dev->temp_buffer, VL53L8CX_XTALK_BUFFER_SIZE);
		(void)memcpy(signal_grid, &(p_dev->temp_buffer[0x34]),
			sizeof(signal_grid));

		for (j = 0; j < (int8_t)4; j++)
		{
			for (i = 0; i < (int8_t)4 ; i++)
			{
				signal_grid[i+(4*j)] =
				(signal_grid[(2*i)+(16*j)+0]
				+ signal_grid[(2*i)+(16*j)+1]
				+ signal_grid[(2*i)+(16*j)+8]
				+ signal_grid[(2*i)+(16*j)+9])/(uint32_t)4;
			}
		}
	    (void)memset(&signal_grid[0x10], 0, (uint32_t)192);
	    (void)memcpy(&(p_dev->temp_buffer[0x34]),
                  signal_grid, sizeof(signal_grid));
	    VL53L8CX_SwapBuffer(p_dev->temp_buffer, VL53L8CX_XTALK_BUFFER_SIZE);
	    (void)memcpy(&(p_dev->temp_buffer[0x134]),
	    profile_4x4, sizeof(profile_4x4));
	    (void)memset(&(p_dev->temp_buffer[0x078]),0 ,
                         (uint32_t)4*sizeof(uint8_t));
	}

	status |= VL53L8CX_WrMulti(&(p_dev->platform), 0x2cf8,
			p_dev->temp_buffer, VL53L8CX_XTALK_BUFFER_SIZE);
	status |=_vl53l8cx_poll_for_answer(p_dev, 4, 1,
			VL53L8CX_UI_CMD_STATUS, 0xff, 0x03);

	return status;
}


/* ENTRYLENS CHANGE: renamed, read_image added */
uint8_t vl53l8cx_init_streamed(
		VL53L8CX_Configuration		*p_dev,
		Vl53l8cxImageRead_t		read_image)
{
	uint8_t tmp, status = VL53L8CX_STATUS_OK;
	uint8_t pipe_ctrl[] = {VL53L8CX_NB_TARGET_PER_ZONE, 0x00, 0x01, 0x00};
	uint32_t single_range = 0x01;
	uint32_t crc_checksum = 0x00;

	p_dev->default_xtalk = (uint8_t*)VL53L8CX_DEFAULT_XTALK;
	p_dev->default_configuration = (uint8_t*)VL53L8CX_DEFAULT_CONFIGURATION;
	p_dev->is_auto_stop_enabled = (uint8_t)0x0;

	/* SW reboot sequence */
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x7fff, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x0009, 0x04);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x000F, 0x40);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x000A, 0x03);
	status |= VL53L8CX_RdByte(&(p_dev->platform), 0x7FFF, &tmp);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x000C, 0x01);

	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x0101, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x0102, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x010A, 0x01);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x4002, 0x01);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x4002, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x010A, 0x03);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x0103, 0x01);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x000C, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x000F, 0x43);
	status |= VL53L8CX_WaitMs(&(p_dev->platform), 1);

	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x000F, 0x40);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x000A, 0x01);
	status |= VL53L8CX_WaitMs(&(p_dev->platform), 100);

	/* Wait for sensor booted (several ms required to get sensor ready ) */
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x7fff, 0x00);
	status |= _vl53l8cx_poll_for_answer(p_dev, 1, 0, 0x06, 0xff, 1);
	if(status != (uint8_t)0){
		goto exit;
	}

	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x000E, 0x01);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x7fff, 0x02);

	/* Enable FW access */
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x7fff, 0x01);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x06, 0x01);
	status |= _vl53l8cx_poll_for_answer(p_dev, 1, 0, 0x21, 0xFF, 0x4);

	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x7fff, 0x00);

	/* Enable host access to GO1 */
	status |= VL53L8CX_RdByte(&(p_dev->platform), 0x7fff, &tmp);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x0C, 0x01);

	/* Power ON status */
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x7fff, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x101, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x102, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x010A, 0x01);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x4002, 0x01);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x4002, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x010A, 0x03);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x103, 0x01);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x400F, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x21A, 0x43);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x21A, 0x03);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x21A, 0x01);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x21A, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x219, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x21B, 0x00);

	/* Wake up MCU */
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x7fff, 0x00);
	status |= VL53L8CX_RdByte(&(p_dev->platform), 0x7fff, &tmp);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x7fff, 0x01);

	/* Download FW into VL53L8CX */
	/* ENTRYLENS CHANGE: the image is streamed from read_image in chunks of temp_buffer size,
	 * instead of three writes from the image array (0x8000, 0x8000 and 0x5000 bytes into
	 * pages 0x09, 0x0a and 0x0b). */
	status |= stream_firmware(p_dev, read_image, 0x09, 0x00000, 0x8000);
	status |= stream_firmware(p_dev, read_image, 0x0a, 0x08000, 0x8000);
	status |= stream_firmware(p_dev, read_image, 0x0b, 0x10000, 0x5000);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x7fff, 0x01);

	/* Check if FW correctly downloaded */
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x7fff, 0x01);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x06, 0x03);

	status |= VL53L8CX_WaitMs(&(p_dev->platform), 5);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x7fff, 0x00);
	status |= VL53L8CX_RdByte(&(p_dev->platform), 0x7fff, &tmp);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x0C, 0x01);

	/* Reset MCU and wait boot */
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x7FFF, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x114, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x115, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x116, 0x42);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x117, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x0B, 0x00);
	status |= VL53L8CX_RdByte(&(p_dev->platform), 0x7fff, &tmp);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x0C, 0x00);
	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x0B, 0x01);

	status |= _vl53l8cx_poll_for_mcu_boot(p_dev);
	if(status != (uint8_t)0){
		goto exit;
	}

	status |= VL53L8CX_WrByte(&(p_dev->platform), 0x7fff, 0x02);

	/* Firmware checksum */
	status |= VL53L8CX_RdMulti(&(p_dev->platform), (uint16_t)(0x812FFC & 0xFFFF),
			p_dev->temp_buffer, 4);
	VL53L8CX_SwapBuffer(p_dev->temp_buffer, 4);
	memcpy((uint8_t*)&crc_checksum, &(p_dev->temp_buffer[0]), 4);
	if (crc_checksum != (uint32_t)0xc0b6c9e)
	{
		status |= VL53L8CX_STATUS_FW_CHECKSUM_FAIL;
		goto exit;
	}

	/* Get offset NVM data and store them into the offset buffer */
	status |= VL53L8CX_WrMulti(&(p_dev->platform), 0x2fd8,
		(uint8_t*)VL53L8CX_GET_NVM_CMD, sizeof(VL53L8CX_GET_NVM_CMD));
	status |= _vl53l8cx_poll_for_answer(p_dev, 4, 0,
		VL53L8CX_UI_CMD_STATUS, 0xff, 2);
	status |= VL53L8CX_RdMulti(&(p_dev->platform), VL53L8CX_UI_CMD_START,
		p_dev->temp_buffer, VL53L8CX_NVM_DATA_SIZE);
	(void)memcpy(p_dev->offset_data, p_dev->temp_buffer,
		VL53L8CX_OFFSET_BUFFER_SIZE);
	status |= _vl53l8cx_send_offset_data(p_dev, VL53L8CX_RESOLUTION_4X4);

	/* Set default Xtalk shape. Send Xtalk to sensor */
	(void)memcpy(p_dev->xtalk_data, (uint8_t*)VL53L8CX_DEFAULT_XTALK,
		VL53L8CX_XTALK_BUFFER_SIZE);
	status |= _vl53l8cx_send_xtalk_data(p_dev, VL53L8CX_RESOLUTION_4X4);

	/* Send default configuration to VL53L8CX firmware */
	status |= VL53L8CX_WrMulti(&(p_dev->platform), 0x2c34,
		p_dev->default_configuration,
		sizeof(VL53L8CX_DEFAULT_CONFIGURATION));
	status |= _vl53l8cx_poll_for_answer(p_dev, 4, 1,
		VL53L8CX_UI_CMD_STATUS, 0xff, 0x03);

	status |= vl53l8cx_dci_write_data(p_dev, (uint8_t*)&pipe_ctrl,
		VL53L8CX_DCI_PIPE_CONTROL, (uint16_t)sizeof(pipe_ctrl));
#if VL53L8CX_NB_TARGET_PER_ZONE != 1
	tmp = VL53L8CX_NB_TARGET_PER_ZONE;
	status |= vl53l8cx_dci_replace_data(p_dev, p_dev->temp_buffer,
		VL53L8CX_DCI_FW_NB_TARGET, 16,
	(uint8_t*)&tmp, 1, 0x0C);
#endif

	status |= vl53l8cx_dci_write_data(p_dev, (uint8_t*)&single_range,
			VL53L8CX_DCI_SINGLE_RANGE,
			(uint16_t)sizeof(single_range));

exit:
	return status;
}
