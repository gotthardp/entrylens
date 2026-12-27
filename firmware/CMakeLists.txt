# SPDX-License-Identifier: MPL-2.0
cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME firmware)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for ASM and C languages
enable_language(C ASM)

# __FILE__ relative to this folder, so the firmware does not contain the developer's local path;
# the debug information keeps the full paths for the debugger
add_compile_options("-fmacro-prefix-map=${CMAKE_SOURCE_DIR}/=")

# Monocypher and detools, downloaded once into external/ and checked against pinned hashes
include(cmake/external.cmake)
include(cmake/targets.cmake)

# Each firmware links with its own flash region (target_flash_region), not the toolchain file's
# linker script (the path as in cubemx/cmake/gcc-arm-none-eabi.cmake)
string(REPLACE "-T \"${CMAKE_SOURCE_DIR}/STM32WLE5XX_FLASH.ld\"" ""
    CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS}")
# Debug at -Og rather than the toolchain file's -O0: the operational firmware must fit its
# 212 KB slot (DESIGN.md Section 1.1)
set(CMAKE_C_FLAGS_DEBUG "-Og -g3")

# Public key the bootloader checks staged images with (DESIGN.md Section 4.7.1)
set(FW_SIGNING_KEY ${CMAKE_SOURCE_DIR}/dev.pub CACHE FILEPATH
    "Ed25519 public key for firmware signatures, 64 hex digits")
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# VL53L8CX ULD: two targets per zone (closest first), for the detection algorithm (TRACKER.md).
# The ULD's platform.h only sets 1 when this is undefined. Set for every target, as the ULD,
# Board/tof.c and both firmwares must agree on the results layout.
add_compile_definitions(VL53L8CX_NB_TARGET_PER_ZONE=2U)
# Only the outputs Board/tof.c reads (target count, distance, status) are transferred: 520
# instead of 2092 bytes per frame over I2C (about 4 instead of 15 ms), and 2.6 KB less RAM.
add_compile_definitions(
    VL53L8CX_DISABLE_AMBIENT_PER_SPAD
    VL53L8CX_DISABLE_NB_SPADS_ENABLED
    VL53L8CX_DISABLE_SIGNAL_PER_SPAD
    VL53L8CX_DISABLE_RANGE_SIGMA_MM
    VL53L8CX_DISABLE_REFLECTANCE_PERCENT
    VL53L8CX_DISABLE_MOTION_INDICATOR
)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add STM32CubeMX generated sources
add_subdirectory(cubemx/cmake/stm32cubemx)

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user sources here
    App/app.c
    App/dev_stats.c
    App/faults.c
    App/frame_log.c
    App/fw_update.c
    App/led.c
    App/nfc_check.c
    App/passages.c
    App/reset_guard.c
    App/sensor.c
    App/tracker.c
    App/uplink.c
    App/view.c
    Board/board.c
    Board/crc.c
    Board/device_config.c
    Board/fw_image.c
    Board/fw_mailbox.c
    Board/fw_receive.c
    Board/hex.c
    Board/nfc.c
    Board/nfc_tag.c
    Board/nor_flash.c
    Board/nor_record.c
    Board/tof.c
    Board/vl53l8cx_nor_init.c
    ${CMAKE_BINARY_DIR}/fw_key/fw_key.c
)
# The public key both the bootloader and the firmware check staged images with
write_signing_key(${FW_SIGNING_KEY} ${CMAKE_BINARY_DIR}/fw_key/fw_key.c)
# The update's patch state in SRAM2 (Board/fw_receive.c), as RAM1 is nearly full
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE FW_RECEIVE_IN_SRAM2)

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined include paths
    App
    Board
    ${CMAKE_BINARY_DIR}/app
)

# FW_VERSION from VERSION (cmake/version.cmake), refreshed on every build; sent on FPort 2 and
# written into the NFC tag
add_custom_target(fw_version
    COMMAND ${CMAKE_COMMAND} -DVERSION=${CMAKE_SOURCE_DIR}/VERSION -DDIR=${CMAKE_SOURCE_DIR}
        -DOUT=${CMAKE_BINARY_DIR}/app/fw_version.h -DNAME=FW_VERSION
        -P ${CMAKE_SOURCE_DIR}/cmake/version.cmake
    BYPRODUCTS ${CMAKE_BINARY_DIR}/app/fw_version.h
    VERBATIM
)
add_dependencies(${CMAKE_PROJECT_NAME} fw_version)

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined symbols
)

# Development build: the frames as JSON lines on the UART (DESIGN.md Section 4.6)
option(DEVELOPMENT "Operational firmware development build" OFF)
if(DEVELOPMENT)
    target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE APP_DEVELOPMENT)
endif()

# Fault injection, to check the fault paths (App/app.c): cmake --preset Debug -DAPP_INJECT=<names>,
# comma-separated
# HANG (stops refreshing the watchdog 3 s after start-up), NO_CONFIG (record treated as invalid),
# FAST_UPLINKS (an uplink every 30 s, rejoin after 6 uplinks without a downlink), NO_IMAGE (image
# record treated as invalid), NOR_ERROR (first image load fails on the NOR), TOF_STALL (sensor
# stopped 10 s after each start of ranging), NFC_FAIL (first NFC check gets no answer),
# UPDATE_FROM_FLASH (a patch programmed at 0x08032000 goes through the update code at start-up,
# App/fw_update.c)
set(APP_INJECT "" CACHE STRING "Operational firmware fault injection (empty: none)")
if(APP_INJECT)
    string(REPLACE "," ";" APP_INJECT_LIST "${APP_INJECT}")
    foreach(name IN LISTS APP_INJECT_LIST)
        target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE APP_INJECT_${name})
    endforeach()
    target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE APP_INJECT="${APP_INJECT}")
endif()

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx
    monocypher
    detools

    # Add user defined libraries
)

# In the application slot behind the 512-byte image header: 0x0800A200 up to the LoRaWAN
# stack's context page at 0x0803F000 (DESIGN.md Section 1.1)
target_flash_region(${CMAKE_PROJECT_NAME} 0x0800A200 216576)
# The binary and the unsigned image (header and binary) that SWD programs into the slot
add_custom_command(TARGET ${CMAKE_PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -DSIZE=${CMAKE_SIZE} -DLIMIT=216576
        -DELF=$<TARGET_FILE:${CMAKE_PROJECT_NAME}>
        -P ${CMAKE_SOURCE_DIR}/cmake/check_size.cmake
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${CMAKE_PROJECT_NAME}>
        ${CMAKE_BINARY_DIR}/firmware.bin
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/fw_image.py header
        ${CMAKE_BINARY_DIR}/firmware.bin ${CMAKE_BINARY_DIR}/app/fw_version.h
        ${CMAKE_BINARY_DIR}/firmware-unsigned.bin
    BYPRODUCTS ${CMAKE_BINARY_DIR}/firmware.bin ${CMAKE_BINARY_DIR}/firmware-unsigned.bin
    VERBATIM
)

# VL53L8CX ULD (X-CUBE-TOF1): its #include "platform.h" means porting/platform.h, but the
# LoRaWAN template's Core/Inc/platform.h comes first on the include path. -iquote directories
# are searched before -I directories, so the ULD finds its own header; STM32_Drivers holds no
# other file that includes "platform.h".
target_compile_options(STM32_Drivers PRIVATE
    "-iquote${CMAKE_SOURCE_DIR}/cubemx/Drivers/BSP/Components/vl53l8cx/porting"
)

# ST's ranging-sensor board wrapper and its component driver (vl53l8cx.c) are not used: the
# wrapper's reset toggles an LPn pin, which this board ties high (R20), neither can load the
# sensor image from the NOR, and the component driver reads ULD outputs disabled above.
set_source_files_properties(${CMAKE_SOURCE_DIR}/cubemx/X-CUBE-TOF1/Target/custom_ranging_sensor.c
    PROPERTIES HEADER_FILE_ONLY TRUE
)
set_source_files_properties(${CMAKE_SOURCE_DIR}/cubemx/Drivers/BSP/Components/vl53l8cx/vl53l8cx.c
    TARGET_DIRECTORY STM32_Drivers
    PROPERTIES HEADER_FILE_ONLY TRUE
)

# Setup firmware (DESIGN.md Section 2): the CubeMX application sources without the LoRaWAN
# application (cubemx/LoRaWAN/), the LoRaWAN stack and the radio driver. AppSetup/ provides
# MX_LoRaWAN_Init() and MX_LoRaWAN_Process(), which the generated main() calls.
get_target_property(APPSETUP_MX_SOURCES ${CMAKE_PROJECT_NAME} SOURCES)
list(FILTER APPSETUP_MX_SOURCES EXCLUDE REGEX "/LoRaWAN/|(^|/)App/|fw_image|fw_mailbox|fw_receive|fw_key")
add_executable(appsetup)
target_sources(appsetup PRIVATE
    ${APPSETUP_MX_SOURCES}
    AppSetup/appsetup.c
    AppSetup/setup_steps.c
    AppSetup/tof_image.c
    Board/board.c
    Board/nor_flash.c
    Board/nor_record.c
    Board/crc.c
    Board/tof.c
    Board/vl53l8cx_nor_init.c
    Board/device_config.c
    Board/hex.c
    Board/nfc.c
    Board/nfc_tag.c
    AppSetup/rak_record.c
)
# Our files that include the ULD need its platform.h too (see the STM32_Drivers note above);
# per file, as Core files include the LoRaWAN platform.h.
set_source_files_properties(Board/tof.c Board/vl53l8cx_nor_init.c TARGET_DIRECTORY appsetup
    PROPERTIES COMPILE_OPTIONS "-iquote${CMAKE_SOURCE_DIR}/cubemx/Drivers/BSP/Components/vl53l8cx/porting")
target_include_directories(appsetup PRIVATE AppSetup Board ${CMAKE_BINARY_DIR}/appsetup)
target_link_libraries(appsetup stm32cubemx STM32_Drivers Utilities ${TOOLCHAIN_LINK_LIBRARIES})
target_link_options(appsetup PRIVATE -Wl,-Map=appsetup.map)
target_flash_region(appsetup 0x08000000 256K)

# Check of the fail and skip paths: cmake --preset Debug -DAPPSETUP_FORCE_FAIL=<step>
set(APPSETUP_FORCE_FAIL "" CACHE STRING "Setup firmware step forced to fail (empty: none)")
if(APPSETUP_FORCE_FAIL)
    target_compile_definitions(appsetup PRIVATE APPSETUP_FORCE_FAIL=${APPSETUP_FORCE_FAIL})
endif()

# Fault injection, to check the fault paths (setup_steps.c):
#   cmake --preset Debug -DAPPSETUP_INJECT=<name>
# IMAGE_BEFORE_6, IMAGE_BEFORE_9 (bit error in the NOR image record), RAILS_OFF, SLOW_STEP_5
set(APPSETUP_INJECT "" CACHE STRING "Setup firmware fault injection (empty: none)")
if(APPSETUP_INJECT)
    target_compile_definitions(appsetup PRIVATE APPSETUP_INJECT_${APPSETUP_INJECT})
endif()

# The log names the test options, so the station refuses such a build
set(APPSETUP_TEST_OPTIONS "")
if(APPSETUP_FORCE_FAIL)
    list(APPEND APPSETUP_TEST_OPTIONS "forcefail=${APPSETUP_FORCE_FAIL}")
endif()
if(APPSETUP_INJECT)
    list(APPEND APPSETUP_TEST_OPTIONS "inject=${APPSETUP_INJECT}")
endif()
if(APPSETUP_TEST_OPTIONS)
    list(JOIN APPSETUP_TEST_OPTIONS "," APPSETUP_TEST_OPTIONS)
    target_compile_definitions(appsetup PRIVATE APPSETUP_TEST_BUILD="${APPSETUP_TEST_OPTIONS}")
endif()

# Fixture target distance for step 9: cmake --preset Debug -DAPPSETUP_TARGET_MM=<mm>
set(APPSETUP_TARGET_MM "" CACHE STRING "Step 9 target distance in mm (empty: not checked)")
if(APPSETUP_TARGET_MM)
    target_compile_definitions(appsetup PRIVATE APPSETUP_TARGET_MM=${APPSETUP_TARGET_MM})
endif()

# APPSETUP_VERSION from VERSION, refreshed on every build
add_custom_target(appsetup_version
    COMMAND ${CMAKE_COMMAND} -DVERSION=${CMAKE_SOURCE_DIR}/VERSION
        -DDIR=${CMAKE_SOURCE_DIR} -DOUT=${CMAKE_BINARY_DIR}/appsetup/appsetup_version.h
        -DNAME=APPSETUP_VERSION -P ${CMAKE_SOURCE_DIR}/cmake/version.cmake
    BYPRODUCTS ${CMAKE_BINARY_DIR}/appsetup/appsetup_version.h
    VERBATIM
)
add_dependencies(appsetup appsetup_version)

# The image must end below RAK's record at 0x08037000, which a full erase would destroy
add_custom_command(TARGET appsetup POST_BUILD
    COMMAND ${CMAKE_COMMAND} -DSIZE=${CMAKE_SIZE} -DELF=$<TARGET_FILE:appsetup> -DLIMIT=225280
        -P ${CMAKE_SOURCE_DIR}/cmake/check_size.cmake
)

# Bootloader (DESIGN.md Section 3): its own start-up (AppBoot/boot_hw.c) instead of the CubeMX
# main.c, the HAL drivers, the tag driver and the I2C2 bus of the CubeMX sources. -Os in every
# build type, so the HAL sources are compiled here instead of taking the build type's library.
get_target_property(APPBOOT_DRIVER_SOURCES STM32_Drivers SOURCES)
list(FILTER APPBOOT_DRIVER_SOURCES INCLUDE
    REGEX "STM32WLxx_HAL_Driver/|system_stm32wlxx|st25dvxxkc")
add_executable(appboot)
target_sources(appboot PRIVATE
    ${APPBOOT_DRIVER_SOURCES}
    cubemx/startup_stm32wle5xx.s
    cubemx/Core/Src/custom_bus.c
    cubemx/NFC7/custom_nfc07a1_nfctag.c
    AppBoot/appboot.c
    AppBoot/boot_hw.c
    Board/board.c
    Board/fw_image.c
    Board/fw_mailbox.c
    Board/fw_receive.c
    Board/nfc.c
    Board/nfc_tag.c
    Board/nor_flash.c
    ${CMAKE_BINARY_DIR}/fw_key/fw_key.c
)
target_include_directories(appboot PRIVATE AppBoot Board ${CMAKE_BINARY_DIR}/appboot)
target_compile_options(appboot PRIVATE -Os)
target_link_libraries(appboot stm32cubemx monocypher detools ${TOOLCHAIN_LINK_LIBRARIES})
target_link_options(appboot PRIVATE -Wl,-Map=appboot.map)
target_flash_region(appboot 0x08000000 40K)

# BL_VERSION from VERSION, refreshed on every build
add_custom_target(appboot_version
    COMMAND ${CMAKE_COMMAND} -DVERSION=${CMAKE_SOURCE_DIR}/VERSION
        -DDIR=${CMAKE_SOURCE_DIR} -DOUT=${CMAKE_BINARY_DIR}/appboot/bl_version.h
        -DNAME=BL_VERSION -P ${CMAKE_SOURCE_DIR}/cmake/version.cmake
    BYPRODUCTS ${CMAKE_BINARY_DIR}/appboot/bl_version.h
    VERBATIM
)
add_dependencies(appboot appboot_version)

add_custom_command(TARGET appboot POST_BUILD
    COMMAND ${CMAKE_COMMAND} -DSIZE=${CMAKE_SIZE} -DELF=$<TARGET_FILE:appboot> -DLIMIT=40960
        -P ${CMAKE_SOURCE_DIR}/cmake/check_size.cmake
)

# Flash over SWD with a CMSIS-DAP (DAPLink) probe:
#   cmake --build --preset Debug --target flash          (bootloader and operational firmware)
#   cmake --build --preset Debug --target flash-appsetup   (setup firmware)
# NRST is wired to the debug connector, so connect under reset (the MCU may sit in Stop mode).
# Then reset via SYSRESETREQ for programming: after an NRST reset the DebugMonitor exception
# stays pending and the flash loader traps into it as soon as it runs.
# `program` erases only the pages it writes, so RAK's record survives.
find_program(OPENOCD openocd)
set(OPENOCD_CONNECT
    -f interface/cmsis-dap.cfg -c "transport select swd"
    -f target/stm32wlx.cfg
    -c "reset_config srst_only srst_nogate connect_assert_srst"
    -c "init"
    -c "reset_config none"
)
add_custom_target(flash
    COMMAND ${OPENOCD} ${OPENOCD_CONNECT}
        -c "program $<TARGET_FILE:appboot> verify"
        -c "program ${CMAKE_BINARY_DIR}/firmware-unsigned.bin verify 0x0800A000 reset exit"
    DEPENDS appboot ${CMAKE_PROJECT_NAME}
    USES_TERMINAL
    COMMENT "Flashing the bootloader and the operational firmware with OpenOCD"
)
add_custom_target(flash-appsetup
    COMMAND ${OPENOCD} ${OPENOCD_CONNECT}
        -c "program $<TARGET_FILE:appsetup> verify reset exit"
    DEPENDS appsetup
    USES_TERMINAL
    COMMENT "Flashing appsetup.elf with OpenOCD"
)
