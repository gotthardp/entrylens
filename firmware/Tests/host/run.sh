#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Builds and runs the host tests; call from the firmware folder, after a cmake --preset has
# downloaded the external libraries (README).
set -e
out=build/host/tests
mkdir -p build/host
mono=external/monocypher-4.0.3/src
detools=external/detools-0.53.1/c
defs="-DENDNODE -DDETOOLS_CONFIG_FILE_IO=0 -DDETOOLS_CONFIG_COMPRESSION_NONE=0
      -DDETOOLS_CONFIG_COMPRESSION_LZMA=0 -DDETOOLS_CONFIG_COMPRESSION_CRLE=0"
modem=cubemx/Middlewares/Third_Party/LoRaWAN/smtc_modem_api
incs="-ITests/host/fakes -IBoard -IAppSetup -IApp -ITests/host -I$modem -I$mono -I$mono/optional -I$detools
      -I$detools/heatshrink"
# The external libraries without our warning options and the sanitizers, which stop at a bad access
for src in $mono/monocypher.c $mono/optional/monocypher-ed25519.c $detools/detools.c \
           $detools/heatshrink/heatshrink_decoder.c; do
    gcc -std=c11 -O2 $defs $incs -c -o "$out.$(basename "$src").o" "$src"
done
gcc -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    $defs $incs -o "$out" \
    Tests/host/test_host.c Tests/host/test_fw.c Tests/host/test_mailbox.c \
    Tests/host/test_uplink.c Tests/host/test_nor_record.c Tests/host/fake_nor.c Tests/host/fake_board.c \
    Board/crc.c Board/nfc_tag.c Board/hex.c AppSetup/rak_record.c App/tracker.c App/uplink.c App/view.c \
    Board/fw_image.c Board/fw_mailbox.c Board/fw_receive.c Board/nor_record.c \
    "$out".*.o -lm
"$out" Tests/data/rak_08037000.bin
