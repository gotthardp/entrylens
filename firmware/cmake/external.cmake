# SPDX-License-Identifier: MPL-2.0
#
# External libraries, kept out of the repository: each is downloaded once into external/
# (gitignored, shared by all build trees) from a pinned release URL and checked against a
# pinned hash; a mismatch stops the configure. Later configures work offline.

set(EXTERNAL_DIR ${CMAKE_CURRENT_LIST_DIR}/../external)

# Downloads URL to external/FILE unless present, checks HASH (ALGO=hex) and extracts the archive
# to external/; DIR is the folder the archive contains.
function(fetch_external FILE URL HASH DIR)
    set(archive ${EXTERNAL_DIR}/${FILE})
    string(REPLACE "=" ";" hash_parts ${HASH})
    list(GET hash_parts 0 algo)
    list(GET hash_parts 1 expected)
    if(NOT EXISTS ${archive})
        message(STATUS "Downloading ${URL}")
        file(DOWNLOAD ${URL} ${archive}.part EXPECTED_HASH ${HASH} STATUS status TLS_VERIFY ON)
        list(GET status 0 code)
        if(NOT code EQUAL 0)
            file(REMOVE ${archive}.part)
            message(FATAL_ERROR "Download of ${URL} failed: ${status}")
        endif()
        file(RENAME ${archive}.part ${archive})
    endif()
    file(${algo} ${archive} actual)
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "${archive} does not match its pinned hash; delete it to download again")
    endif()
    if(NOT EXISTS ${EXTERNAL_DIR}/${DIR})
        file(ARCHIVE_EXTRACT INPUT ${archive} DESTINATION ${EXTERNAL_DIR})
    endif()
endfunction()

# Monocypher 4.0.3 (BSD-2-Clause or CC0): SHA-512 and Ed25519 signature checks (DESIGN.md
# Section 4.7.1). The hash is the SHA-512 the author publishes next to the download.
fetch_external(monocypher-4.0.3.tar.gz
    https://monocypher.org/download/monocypher-4.0.3.tar.gz
    SHA512=40904ada5c7ee4f7741733e38b69a30a4b0561cbffba5ffe7c2dce16136d540251ec0d9056ff606510d3b5b708fb8a40db7e0870d4a0b2dc17ba2bfb880f8965
    monocypher-4.0.3)
set(MONOCYPHER_DIR ${EXTERNAL_DIR}/monocypher-4.0.3/src)
add_library(monocypher STATIC
    ${MONOCYPHER_DIR}/monocypher.c
    ${MONOCYPHER_DIR}/optional/monocypher-ed25519.c
)
target_include_directories(monocypher PUBLIC ${MONOCYPHER_DIR} ${MONOCYPHER_DIR}/optional)
target_compile_options(monocypher PRIVATE -Os)

# detools 0.53.1 (BSD-2-Clause): the C patch decoder (DESIGN.md Section 4.7.2), from the release
# tag's archive, which holds the C library (the PyPI package does not). Its version must match the
# Python detools that makes the patches (tools/requirements.txt). Only sequential patches with
# heatshrink compression (window 8, lookahead 7, the decoder's static defaults) are built in.
fetch_external(detools-0.53.1.tar.gz
    https://github.com/eerimoq/detools/archive/refs/tags/0.53.1.tar.gz
    SHA256=fb35357c65e0db19734a91c9ee15d97d33f69428da211c940a2185fe127d3f7d
    detools-0.53.1)
set(DETOOLS_DIR ${EXTERNAL_DIR}/detools-0.53.1/c)
add_library(detools STATIC
    ${DETOOLS_DIR}/detools.c
    ${DETOOLS_DIR}/heatshrink/heatshrink_decoder.c
)
target_include_directories(detools PUBLIC ${DETOOLS_DIR} ${DETOOLS_DIR}/heatshrink)
target_compile_definitions(detools PUBLIC
    DETOOLS_CONFIG_FILE_IO=0
    DETOOLS_CONFIG_COMPRESSION_NONE=0
    DETOOLS_CONFIG_COMPRESSION_LZMA=0
    DETOOLS_CONFIG_COMPRESSION_CRLE=0
    DETOOLS_CONFIG_COMPRESSION_HEATSHRINK=1
)
target_compile_options(detools PRIVATE -Os)
