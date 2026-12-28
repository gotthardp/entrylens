# Entrylens Firmware

Firmware for the STM32WLE5 in the RAK3172, built from one STM32CubeMX project:

- **Setup firmware** (`appsetup`): checks a new board and writes its per-device data.
- **Bootloader** (`appboot`): starts the operational firmware, installs a received update, and
  receives a full image over NFC when the operational firmware does not run.
- **Operational firmware** (`firmware`): counts passages, reports over LoRaWAN and receives
  firmware updates over NFC.

Design: [DESIGN.md](DESIGN.md); hardware: [../hardware/DESIGN.md](../hardware/DESIGN.md).


## Requirements

```sh
sudo apt install gcc-arm-none-eabi cmake ninja-build openocd python3 python3-serial \
    python3-cryptography python3-venv rsync
```

A CMSIS-DAP probe (DAPLink) on the SWD connector; it also provides the service UART
`/dev/ttyACM0`. STM32CubeMX is needed only to change `cubemx/firmware.ioc`.

The first build needs internet access: it downloads two libraries into `external/`
(not in the repository) and checks each against the hash pinned in `cmake/external.cmake`;
later builds work offline. They are Monocypher 4.0.3 (SHA-512 and Ed25519 for signed
images) and the C patch decoder of detools 0.53.1 (firmware update patches). The Python tools
that make and sign images need the packages of `tools/requirements.txt`, in a virtual environment:

```sh
python3 -m venv external/venv
external/venv/bin/pip install -r tools/requirements.txt
```

On WSL2, pass the probe through with [usbipd-win](https://github.com/dorssel/usbipd-win), from
an administrator PowerShell on Windows:

```powershell
usbipd list                          # find the probe's BUSID
usbipd bind --busid <BUSID>          # once per probe
usbipd attach --wsl --busid <BUSID>  # after each replug
```


## Building and flashing

```sh
make debug                                            # firmware, appsetup and appboot .elf
cmake --build --preset Debug --target flash           # bootloader and operational firmware
cmake --build --preset Debug --target flash-appsetup  # setup firmware
```

The operational firmware runs behind the bootloader (`appboot.elf`, DESIGN.md Section 3). The
build also writes `firmware-unsigned.bin`, the image with its header, which `flash` programs into
the application slot at 0x0800A000. The setup firmware overwrites the bootloader; `flash` programs
both again. The bootloader logs each start, install and recovery on the UART, lines starting with
`BOOT`.

All three firmwares take their version from the file `VERSION` (DESIGN.md Section 4.3). To release,
change the file and commit it: the build then reports e.g. `1.3.0`. Later commits under `firmware/`
add `-<commits>-g<commit>`, uncommitted changes `-dirty`.

Images for the staging area must be signed (releases: see below). The build embeds the development
public key `dev.pub`; its private key stays on the developer's computer, in
`~/.config/entrylens/dev-signing.pem`. Someone else makes their own pair and builds with
`-DFW_SIGNING_KEY=<their .pub>`. Signing, patching and checking with `fw_image.py`:

```sh
external/venv/bin/python tools/fw_image.py keygen <private.pem> <public.pub>
make release PUBLIC=dev.pub                           # the release build, in build/Release/
external/venv/bin/python tools/fw_image.py sign build/Release/firmware-unsigned.bin \
    ~/.config/entrylens/dev-signing.pem firmware-signed.bin
external/venv/bin/python tools/fw_image.py patch firmware-signed.bin full.patch
external/venv/bin/python tools/fw_image.py check firmware-signed.bin --public dev.pub
```

Flashing never erases fully, so RAK's factory record (the DevEUI) survives until the setup
firmware has copied it to the NOR.
A full chip erase also resets the LoRaWAN DevNonce: flush the device's DevNonces in ChirpStack,
or it cannot join.

Setup firmware options (`cmake --preset Debug -D<option>=<value>`; they stay in the cache):

| Option                | Description                                                      |
|-----------------------|------------------------------------------------------------------|
| `APPSETUP_TARGET_MM`  | Fixture target distance for step 9; empty: not checked           |
| `APPSETUP_INJECT`     | Fault injection: `IMAGE_BEFORE_6`, `IMAGE_BEFORE_9`, `RAILS_OFF`, `SLOW_STEP_5` |
| `APPSETUP_FORCE_FAIL` | Step forced to fail                                              |

The station accepts only production builds: a target distance set, no fault options, and built
from committed sources (a version without `-dirty`).

Operational firmware options:

| Option        | Description                                                                  |
|---------------|------------------------------------------------------------------------------|
| `DEVELOPMENT` | `ON`: the tracker's view of each frame as a JSON line on the UART (`TRACKER.md`) |
| `APP_INJECT`  | Fault injection, comma-separated: `HANG`, `NO_CONFIG`, `FAST_UPLINKS`, `NO_IMAGE`, `NOR_ERROR`, `TOF_STALL`, `NFC_FAIL`, `UPDATE_FROM_FLASH` (see `CMakeLists.txt`) |

`UPDATE_FROM_FLASH` tests a firmware update without the phone: at start-up the firmware feeds a
patch from the MCU flash through its update code, as if the phone had sent it, and the bootloader
then installs the result. Build image A with `-DAPP_INJECT=UPDATE_FROM_FLASH` and keep its
`firmware-unsigned.bin`; build image B with another option added (e.g.
`UPDATE_FROM_FLASH,HANG`), sign it and make the patch from A; flash A, then program the patch's
size (4 bytes, little-endian) followed by the patch at 0x08032000, below RAK's record:

```sh
external/venv/bin/python tools/fw_image.py patch --from A.bin B-signed.bin AB.patch
python3 -c "import struct; d=open('AB.patch','rb').read(); open('AB.blob','wb').write(struct.pack('<I', len(d)) + d)"
openocd -f interface/cmsis-dap.cfg -c "transport select swd" -f target/stm32wlx.cfg \
    -c "reset_config srst_only srst_nogate connect_assert_srst" -c init -c "reset_config none" \
    -c "reset halt" -c "flash write_image erase AB.blob 0x08032000 bin" -c "reset run" -c exit
```

Erase it afterwards (`flash erase_address 0x08032000 8192`).

### Releasing

A release is built, signed and put into `../deploy/releases/firmware/` by `make publish`. The
server's package takes it from there, and the app downloads it from the server (`android/DESIGN.md`
Section 4.1).

It is signed with the release key, whose public half is built into the firmware and the bootloader.
Once, make the key pair, keep the private key safe and backed up (without it no sensor accepts
another release), and commit the public key:

```sh
external/venv/bin/python tools/fw_image.py keygen \
    ~/.config/entrylens/release-signing.pem release.pub
```

For each release:

1. Change `VERSION` and commit it.
2. Copy the previous release from the server, as the delta update is made from it (for the first
   release, delete the local folder instead):

   ```sh
   rsync -a --mkpath --delete <server>:/usr/share/entrylens/firmware/ ../deploy/releases/firmware/
   ```
3. Publish the release:

   ```sh
   make publish
   ```

   It builds everything in `build/Release/`, and resets the development and test options there;
   `appboot.elf` is the bootloader for new sensors. Then it signs the image, checks the result,
   replaces the previous release's files with these, and lists the updates in `index.json`:

   | File                                    | Contents                                         |
   |-----------------------------------------|--------------------------------------------------|
   | `entrylens-<version>.bin`               | the signed image, programmed in production       |
   | `entrylens-<version>.update`            | the full image, compressed, sent by the phone    |
   | `entrylens-<previous>-<version>.update` | the delta from the previous release, sent by the phone |

   It refuses a version that is not a release (with `-dirty` or a commit suffix) or already
   published, the development key, and a previous release signed with another key.
4. Test the release on a bench sensor, with the app and the development server (`make dev` in
   `../server/`), which serves `../deploy/releases/`:
   - update the sensor to the release;
   - check that the release takes the next update, as one that cannot needs SWD on every sensor:
     copy `../deploy/releases/`, change any source file, so that the version ends in `-dirty`, run
     `make publish TEST=1 RELEASES=<copy>`, serve the copy (`make dev RELEASES=<copy>`), and update
     the sensor to it.
5. Build the server's package and install it ([deploy README](../deploy/README.md#release-process)).

`make publish TEST=1` makes a release for tests only: it also accepts a version that is not a
release, and the development key (`KEY=~/.config/entrylens/dev-signing.pem PUBLIC=dev.pub`). An
image with an injected fault (`APP_INJECT`) can only be signed with the development key, as every
sensor would install it.


## Tracker display

`tracker_display.py` shows a development build's JSON lines (`TRACKER.md` Section 9):

- Left grid: height above the background; hue by track slot, brightness by height (full at
  800 mm), gray for zones without a track (unassigned or boundary), `.` for no height, a red `x` for
  a zone without a valid reading in this frame.
- Right grid: background distance, red (near) to blue (far, 3 m), gray without one.
- Both grids are transposed: screen rows are zone columns, so the crossing axis runs down the
  screen and the inner half (columns 4-7) is at the bottom.
- One line per active track: slot, position, half (`middle` within the margin around the midline),
  peak height, lost frames.
- Status: frame number, the device's inward and outward counters (as reported in uplinks) and
  fault bits (in red when set), the blind zones in the last 10 s (DESIGN.md Section 4.4), how
  long the image has been still (up to 60 s, when the background follows it), lines lost. While the
  view is not clear, `obstacle` shows for how long instead of the still time, up to 300 s, when
  `view obstructed` appears in red.
- Network, from the stats line every 10 s: joined or joining, time since the last uplink and
  downlink, and uplinks since the last downlink. Downlink RSSI and SNR are not shown: the stack
  reports them only for application downlinks; the uplink signal is in ChirpStack.
- Supply and load, from the stats line: +5V and VDDA (+5V in red outside 4.75 to 5.25 V), CPU
  share of the work (frame read, tracker, JSON line), the longest frame read, tracker and JSON
  line times, and the deepest stack use as a share of the RAM it can grow into (red above
  75 %). Frames lost (fewer frames than TOF_INT interrupts), JSON lines dropped by the trace
  FIFO and saddle pair overflows appear only when present, in red. The stats line itself
  carries averages too (`TRACKER.md` Section 9).
- The device's last 15 log lines. A log or stats line also redraws the screen, with the last
  frame, so it stays current while no frames arrive (sensor stopped, before the first frame).

```
tools/tracker_display.py                                 # live from /dev/ttyACM0
tools/tracker_display.py /dev/ttyACM0 --record rec.txt   # live, and record every line
tools/tracker_display.py rec.txt                         # replay a recording at 15 Hz
tools/tracker_display.py -w 1    # save a snapshot when more than 1 track is active;
                                 # once per occasion, re-armed when the count drops
tools/tracker_display.py -s snapshot_20261213_171500.json
```

Through usbipd, about 0.5 % of the lines are lost. For lossless recordings, detach the probe
from WSL and run the tool on Windows with Python and pyserial (`py tracker_display.py COM5
--record rec.txt`), or record with `type COM5 > C:\TEMP\rec.txt` (port set to 115200 baud) and
replay the file from WSL under `/mnt/c`.


## Setting up a board

One command turns a new board into a finished sensor. It needs the setup firmware (`make debug`)
and a release made with `make publish`, whose bootloader is still in `build/Release/`. With 5.0 V,
the probe, and a flat target at `APPSETUP_TARGET_MM` in front of the VL53L8CX (liner removed):

```sh
tools/setup_board.py
```

1. It checks the release's signature, and that the bootloader has the same key and version.
2. It flashes the setup firmware, shows the log and evaluates it in about 20 s. The LED shows
   mostly green on pass, steady red on fail. A failed board is not programmed.
3. It erases the MCU's flash, programs the bootloader and the release, and sets the boot options
   and the read-out protection.
4. It asks to disconnect the board's power and connect it again, twice: first to check that the
   release starts and that the flash can no longer be read, then to start the sensor again, which
   this check stops.

Exit code 0: pass, 1: board failed, 2: station problem, including a development build. Options:

- `--test-only`: stops after the test (step 2).
- `--unprotect`: sets up a protected board again; it erases the flash first. Flush the device's
  DevNonces in ChirpStack afterwards if it has joined before.
- `--dev`: accepts development builds and a release signed with the development key, `dev.pub`.
- `--port` (default `/dev/ttyACM0`), `--elf` (`build/Debug/appsetup.elf`), `--bootloader`
  (`build/Release/appboot.elf`), `--release-dir` (`../deploy/releases/firmware`), `--public`
  (`release.pub`), `--data-dir` (`~/entrylens-station`).

The data directory gets the logs (`logs/<DevEUI>/`, without keys) and `keys.csv` with each
device's LoRaWAN key and the test's result; register only devices whose run ended with PASS.
**Keep `keys.csv` private and backed up.**


## Tests

```sh
make test
```

It needs the libraries that the first build downloads, and the virtual environment. It tests the
Python tools and, with `Tests/host/run.sh`, the code that needs no hardware; with the fakes in
`Tests/host` also the firmware update through the tag's mailbox, the uplink scheduling and the NOR
records. The firmware update tests use the images and patches in `Tests/data`, signed with a test
key; `Tests/host/make_fw_test_data.py` writes them again (run from this folder with the virtual
environment's Python).


## Source layout

- `App/`: the operational application.
- `AppBoot/`: the bootloader.
- `AppSetup/`: the setup firmware.
- `Board/`: code shared by the firmwares.
- `Tests/`: host tests; `cmake/`: build scripts; `dev.pub`: the public development signing key.
- `tools/`: the Python tools: signing and releases (`fw_image.py`), the setup of new boards
  (`setup_board.py`) and the tracker display (`tracker_display.py`).
- `cubemx/`: the STM32CubeMX project `firmware.ioc` and everything CubeMX generates from it: ST's
  and Semtech's code, not ours. Edit it only between `USER CODE BEGIN` and `END`, and do not delete
  it. The top-level `CMakeLists.txt` adapts it where needed.

To change the configuration, open `cubemx/firmware.ioc` in CubeMX 6.19.0 and generate the code in
place. The `CMakeLists.txt` and `CMakePresets.json` that CubeMX may write there are not used.


## License

[Mozilla Public License 2.0](../LICENSE), except `cubemx/`, which keeps the licences of
STMicroelectronics and Semtech ([cubemx/LICENSE.md](cubemx/LICENSE.md)), and
`Board/vl53l8cx_nor_init.c`, derived from ST's driver (BSD-3-Clause).
