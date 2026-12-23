# SPDX-License-Identifier: MPL-2.0
#
# Helpers for the three firmwares' flash layout (DESIGN.md Section 1.1).

# Writes OUT with CONTENT only if it differs, so unchanged configures do not relink or recompile.
function(write_if_changed OUT CONTENT)
    set(old "")
    if(EXISTS ${OUT})
        file(READ ${OUT} old)
    endif()
    if(NOT old STREQUAL CONTENT)
        file(WRITE ${OUT} "${CONTENT}")
    endif()
endfunction()

# Links TARGET with the CubeMX linker script, its flash region moved to ORIGIN with LENGTH.
# The CubeMX script stays unchanged, so a regeneration cannot undo the layout.
function(target_flash_region TARGET ORIGIN LENGTH)
    set(source ${CMAKE_SOURCE_DIR}/cubemx/STM32WLE5XX_FLASH.ld)
    set(line "ROM    (rx)    : ORIGIN = 0x08000000, LENGTH = 256K")
    file(READ ${source} script)
    string(FIND "${script}" "${line}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "${source} no longer contains \"${line}\"")
    endif()
    string(REPLACE "${line}" "ROM    (rx)    : ORIGIN = ${ORIGIN}, LENGTH = ${LENGTH}"
        script "${script}")
    set(out ${CMAKE_BINARY_DIR}/ld/${TARGET}.ld)
    write_if_changed(${out} "${script}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${source})
    target_link_options(${TARGET} PRIVATE -T ${out})
    set_property(TARGET ${TARGET} APPEND PROPERTY LINK_DEPENDS ${out})
endfunction()

# Writes OUT defining fw_signing_key from KEY_FILE, 32 bytes as 64 hex digits (fw_image.py keygen)
function(write_signing_key KEY_FILE OUT)
    file(READ ${KEY_FILE} key)
    string(STRIP "${key}" key)
    if(NOT key MATCHES "^[0-9a-fA-F]+$")
        message(FATAL_ERROR "${KEY_FILE} must hold an Ed25519 public key as 64 hex digits")
    endif()
    string(LENGTH "${key}" key_length)
    if(NOT key_length EQUAL 64)
        message(FATAL_ERROR "${KEY_FILE} must hold an Ed25519 public key as 64 hex digits")
    endif()
    string(REGEX REPLACE "([0-9a-fA-F][0-9a-fA-F])" "0x\\1U, " bytes "${key}")
    get_filename_component(name ${KEY_FILE} NAME_WE)
    write_if_changed(${OUT} "/* Generated from ${KEY_FILE} by CMake */\n#include \"fw_image.h\"\n\nconst uint8_t fw_signing_key[FW_PUBLIC_KEY_LEN] = { ${bytes}};\nconst char fw_signing_key_name[] = \"${name}\";\n")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${KEY_FILE})
endfunction()
