# SPDX-License-Identifier: MPL-2.0
#
# Builds the firmware, publishes its releases, and installs the current one into the server's
# package; see README.md. Flashing and the build options use CMake directly. Run `make help` for the
# targets.

# Folder with the releases; the firmware's is in firmware/.
RELEASES ?= $(abspath ../deploy/releases)
# Key that signs the release, and its public half, built into the firmware and the bootloader.
KEY ?= $(HOME)/.config/entrylens/release-signing.pem
PUBLIC ?= release.pub
# TEST=1 allows a release for tests only: a version that is not a release, and the development key.
TEST ?=

# Options of the debug build. Set them with CMake, then run `make debug`; build/Debug/ keeps them
# until they are changed, or removed by `make clean`:
#     cmake --preset Debug -D<option>=<value>    # sets one
#     cmake --preset Debug -U<option>            # back to its default
#     cmake -L -N build/Debug                    # shows all
#
# Operational firmware:
#   DEVELOPMENT          ON: writes each frame as a JSON line on the UART, for tracker_display.py
#   APP_INJECT           faults to inject, comma-separated: HANG, NO_CONFIG, FAST_UPLINKS, NO_IMAGE,
#                        NOR_ERROR, TOF_STALL, NFC_FAIL, UPDATE_FROM_FLASH (see CMakeLists.txt)
# Setup firmware (setup_board.py needs the distance, and accepts no faults):
#   APPSETUP_TARGET_MM   distance of the fixture's target in step 9, in mm; default: not checked
#   APPSETUP_FORCE_FAIL  number of the step that is forced to fail
#   APPSETUP_INJECT      one fault to inject: IMAGE_BEFORE_6, IMAGE_BEFORE_9, RAILS_OFF, SLOW_STEP_5
# Operational firmware and bootloader:
#   FW_SIGNING_KEY       public key that updates are checked with; default: dev.pub
#
# `make release` resets them all, and takes the key from PUBLIC.

.PHONY: help release debug publish key install test clean

## help: Show the targets
help:
	@sed -n 's/^## /  /p' $(MAKEFILE_LIST)

## release: Build the release firmware, without signing it, into build/Release/
# -U resets the development and test options, if they were set in this folder.
release:
	@[ -f "$(PUBLIC)" ] || { echo "missing $(PUBLIC): see README.md" >&2; exit 1; }
	cmake --preset Release -U DEVELOPMENT -U 'APP*' -DFW_SIGNING_KEY=$(abspath $(PUBLIC))
	cmake --build --preset Release

## debug: Build the debug firmware into build/Debug/, with the options set there before
debug:
	cmake --preset Debug
	cmake --build --preset Debug

## publish: Build the release firmware, sign it, and put it with its delta update into RELEASES
publish: key release
	external/venv/bin/python tools/fw_image.py publish build/Release/firmware-unsigned.bin \
	    $(RELEASES)/firmware --key $(KEY) --public $(PUBLIC) $(if $(TEST),--test)

# Checked before the build, although only the signing needs it.
key:
	@[ -f "$(KEY)" ] || { echo "missing $(KEY): see README.md" >&2; exit 1; }

## install: Check the release in RELEASES and copy it into DESTDIR, for the package (../deploy)
install:
	python3 tools/fw_image.py install $(RELEASES)/firmware \
	    $(DESTDIR)/usr/share/entrylens/firmware $(if $(TEST),--test)

## test: Run the tests on this computer, without hardware (after a first build, see README.md)
test:
	Tests/host/run.sh
	external/venv/bin/python -m unittest discover -s Tests/host -p "test_*.py"

## clean: Remove the build output, with the options set in build/Debug/; keeps the libraries
clean:
	rm -rf build
