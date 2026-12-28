# Design

Firmware of the Entrylens sensor. Hardware: `../hardware/DESIGN.md`.

## 1. Overview

Three custom bare-metal firmwares (no RAK RUI3), built with CMake from the same STM32CubeMX
project and programmed over SWD in production:

- Setup firmware: checks a new board and writes per-device data in production, then is replaced
  (Section 2).
- Bootloader: starts the operational firmware, installs a received update, and receives a full
  image over NFC when the operational firmware does not run (Section 3).
- Operational firmware: runs on top of the bootloader; counts people, reports over LoRaWAN and
  receives firmware updates over NFC (Section 4).

The setup firmware writes the per-device data and the 84 KB VL53L8CX image into the NOR (Section
2.2), so they take no MCU flash and are not part of firmware updates.

MCU flash (256 KB, 2 KB pages) in operation:

| Address | Size | Content |
|---|---|---|
| 0x08000000 | 40 KB  | Bootloader |
| 0x0800A000 | 212 KB | Application slot: the operational firmware's image, a 512-byte header (Section 4.7.1) and the binary |
| 0x0803F000 | 4 KB   | LoRaWAN stack context (Section 4.3) |

The setup firmware runs alone, without the bootloader, from 0x08000000 in production (Section 2.4).

## 2. Setup firmware

A second CMake target of the firmware project. It carries the VL53L8CX image from ST's ULD
package and must stay below 220 KB, so that flashing it keeps RAK's factory configuration record
at 0x08037000.

### 2.1 Function

The setup firmware checks the board and provisions it in the steps below. Each step has a timeout;
a step is skipped if a step it needs failed. The run takes at most 30 s, with the status LED off.

| Step | Needs | Action | Pass |
|---|---|---|---|
| 1  | -    | Read device ID, revision ID and option bytes | Device ID 0x497; all logged |
| 2  | -    | Read the NOR JEDEC ID; erase, write and read back the staging area's last sector (Section 2.2) | ID 85 60 13; data matches |
| 3  | -    | Scan I2C with +1V8 and +3V3_TOF off | ST25DV04KC answers, VL53L8CX does not |
| 4  | 3    | Read the ST25DV IC_REF | 0x50 |
| 5  | -    | Measure +5V with the ADC | 4.75 - 5.25 V |
| 6  | 2    | Write the NOR records (Section 2.2), keeping records that are already valid and identical | Read-back matches |
| 7  | 4, 6 | Write the NFC configuration and records (Section 2.3) | Read-back matches |
| 8  | 3    | Switch on +3V3_TOF, then +1V8; scan I2C | VL53L8CX added |
| 9  | 6, 8 | Initialise the VL53L8CX from the NOR image; read one 8x8 frame on its data-ready interrupt (TOF_INT), facing the fixture target | At least 60 zones valid; median distance within 10 % of the target distance |
| 10 | -    | Show the result on the status LED: if steps 1-9 passed, blink green 0.9 s, red 0.1 s; otherwise steady red | Pass pattern; anything else, e.g. mostly red from a rotated LED, rejects the board |

The step 9 thresholds are tuned on the first boards.

Steps 6 and 7 use the DevEUI from the first valid source:

1. The existing device configuration record in the NOR, with its DevEUI source, so a repeated run
   keeps the DevEUI once RAK's record has been erased
2. RAK's record at 0x08037000, starting with bytes DD CC BB AA, if its two DevEUI copies agree;
   this is the DevEUI on the RAK3172 label
3. The MCU's UID64

Step 6 also provides the device's LoRaWAN root key (AppKey): the key from an existing valid
device configuration record, otherwise a new random 128-bit key from the MCU's true random number
generator. Each device thus has its own key, and a repeated run keeps it.

The watchdog stays enabled. It is refreshed after each step, and every step's time limit is well
below its period (about 32 s). After a watchdog reset the steps do not run again: the setup
firmware logs `RESULT FAIL watchdog` and shows fail.

The UART log (hardware Section 4.4) has a fixed format, so a station script can parse it:

    SETUP <version> UID64 <uid64> TARGET <mm> [TEST <options>]
    STEP <n> PASS|FAIL|SKIP <details>
    DEVEUI <deveui> RAK|UID64 C<checksum>
    KEY <appkey> C<checksum>
    RESULT PASS|FAIL <failed steps>

TARGET is the fixture target distance the build checks in step 9 (0: not checked); TEST names
fault options of a development build. The station accepts only builds with a target distance,
without TEST and from committed sources. Step 6 adds the DEVEUI and KEY lines when it passes; their
checksum is the CRC-16/MODBUS of the text before it, as in TR005, so the station detects a
corrupted line. The details of a PASS or FAIL line end with the step's duration, e.g. `[131 ms]`.

### 2.2 NOR provisioning

| Offset | Size | Content |
|---|---|---|
| 0x00000 | 4 KB   | Device configuration record |
| 0x01000 | 124 KB | VL53L8CX image record |
| 0x20000 | 384 KB | Staging area: a received image, until installed (Section 4.7) |

An image takes at most the 212 KB of the application slot, so about 170 KB of the staging area and
40 KB of the image record's area stay free.

Both records start with the same 16-byte header. Multi-byte numbers are little-endian; EUIs and
keys are stored most significant byte first, as printed.

Device configuration record:

| Offset | Size | Field |
|---|---|---|
| 0  | 4  | Magic `ELCF` |
| 4  | 2  | Format version, 1 |
| 6  | 2  | Reserved, 0 |
| 8  | 4  | Payload length in bytes, 25 |
| 12 | 4  | CRC32 (zlib) over bytes 0-11 and the payload |
| 16 | 8  | DevEUI |
| 24 | 16 | AppKey |
| 40 | 1  | DevEUI source: 1 = RAK record, 2 = UID64 |

VL53L8CX image record:

| Offset | Size | Field |
|---|---|---|
| 0  | 4  | Magic `ELTF` |
| 4  | 2  | Format version, 1 |
| 6  | 2  | Reserved, 0 |
| 8  | 4  | Payload length in bytes, 16 + image size |
| 12 | 4  | CRC32 (zlib) over bytes 0-11 and the payload |
| 16 | 16 | ULD version string, e.g. `VL53L8CX_2.0.0`, zero-padded |
| 32 | n  | Firmware image |

The header is written last, so an interrupted write leaves no valid record.

The NOR is readable by probing the board, so physical access to a device reveals its key; as keys
are per device, this exposes only that device.

### 2.3 NFC provisioning

The ST25DV04KC static configuration has energy harvesting off (hardware Section 4.7), and the
mailbox mode (MB_MODE) and the GPO pulse on each RF message (GPO1: GPO_EN, RF_PUT_MSG_EN) on, for
firmware updates (Section 4.7). Configuration writes use an I2C security session; the I2C password
stays at its factory default, as only the MCU reaches the I2C bus. The tag refuses writes to its
user memory while the mailbox is enabled (MB_EN), so every firmware writes the records with the
mailbox disabled.

The tag is formatted as an NFC Forum Type 5 Tag (capability container, NDEF TLV). One memory area,
the whole 512-byte user memory, holds an NDEF message of three Text records: the LoRaWAN identity
(Section 2.3.1), then the firmware and bootloader versions (Section 2.3.2).

The area is read-only over RF. The RF configuration is locked so this cannot be undone over RF;
the MCU can still change it over I2C.

#### 2.3.1 LoRaWAN identity

The first record holds the LoRa Alliance TR005 device identification string, so onboarding tools
read the device identity as from a printed QR code:

    LW:D0:<JoinEUI>:<DevEUI>:<ProfileID>:C<Checksum>

Hex digits are upper case. JoinEUI is 0000000000000000. ProfileID is FFFF0001: VendorID FFFF,
which TR005 prescribes before a LoRa Alliance vendor ID is assigned, and VendorProfileID 0001.
The checksum is the CRC-16/MODBUS of everything before ":C", as 4 hex digits.

#### 2.3.2 Versions

The other two records hold the versions, so the Android app reads them also without power. Each
is padded with spaces to a fixed length, so the message never changes its length and the firmware
rewrites only the text:

- Firmware record, `Firmware <version>` (Section 4.3), 41 characters: the operational firmware
  writes its version (Section 4.1), the bootloader `Firmware installing` and `Firmware not
  running` (Section 3). An install in recovery keeps `not running`: the write would disable the
  mailbox and so clear the Result the phone reads during the install.
- Bootloader record, `Bootloader <version>`, 43 characters: the bootloader writes its version
  (Section 3).

The setup firmware writes `Firmware` and `Bootloader` with spaces.

A record is written only when its text changes, so the EEPROM (1 million write cycles) is written
at installs and recoveries, not at every start, which repeated resets could multiply.

### 2.4 Production sequence

The fixture supplies 5.0 V, connects SWD and the service UART, and holds a flat target at a known
distance in front of the VL53L8CX. `tools/setup_board.py` does steps 1 to 3.

1. Flash the setup firmware without a full erase (keeps RAK's record).
2. Wait for the result on the status LED (Section 2.1, step 10). The station stores the UART log
   under the DevEUI (the UID64 if step 6 failed) and moves the KEY line into the key database,
   with the result.
3. If the LED shows pass: set option bytes nSWBOOT0 = 0, nBOOT0 = 1 (hardware Section 4.3), erase
   fully, program the bootloader and the signed release image and set read-out protection
   level 1. Reconnect the power, which loads the options, and check that the release starts and
   that the flash cannot be read over SWD; reconnect the power again, as this check stops the
   firmware. If the LED shows fail, the board goes to repair; its log names the failed steps.
4. Register the device on the network server from the key database (`../docs/installation.md`) and
   check that it joins, which covers the radio and antenna path.

The NFC antenna is not tested in production: step 7 checks the tag contents over I2C only.

Read-out protection keeps the firmware and the LoRaWAN session state from being read over SWD; it
does not protect the AppKey in the NOR (Section 2.2). Reflashing needs a return to level 0, which
erases the MCU flash; the NOR keeps the device data. The erase also resets the LoRaWAN DevNonce
(Section 4.3).

## 3. Bootloader

A third CMake target, at 0x08000000, at most 40 KB, built with -Os in every build type. It is
programmed over SWD and never updated in the field, so it contains only what it needs: drivers for
the NOR, the MCU flash, the NFC tag (with both sensor rails off, so the VL53L8CX cannot block I2C),
the status LED and the UART log; the patch decoder, SHA-512 and the Ed25519 public key (Section
4.7.1). It does not use the radio or the VL53L8CX. It has its own start-up instead of the CubeMX
`main.c`, whose timer server, trace, ADC, RNG and radio would not fit: 31 KB instead of 44 KB.

Its version is the release it was built from (Section 4.3).

### 3.1 Start-up

An image in the application slot is valid with its magic, size, hash and a vector table pointing
into the slot; one in the staging area also needs the signature, as only signed images are
installed.

1. Start the IWDG with the operational firmware's period (Section 4.6), refreshed during long
   steps.
2. Disable the tag's mailbox, write the bootloader's version into the tag's bootloader record
   (Section 2.3.2) if it differs, and log it on the UART.
3. If the staging area holds a valid image other than the installed one, install it (Section 3.3);
   if it holds the installed image, erase its first sector, so it is not checked at every start.
4. Enter NFC recovery (Section 3.2) if the application slot holds no valid image, or after the fast
   watchdog resets of Section 4.6.
5. Update the fast-reset count (Section 4.6) and start the operational firmware from its vector
   table.

The bootloader, not the firmware, sets the fast-reset register before each start, so a firmware that
fails before its own start-up code still reaches recovery. It reads the reset flags without clearing
them, so the operational firmware still sees them. An install sets an install mark, kept over other
resets until the firmware has run 10 min, and clears the reset flags, which concern the replaced
firmware. Entering recovery clears the reset flags and the count, as the firmware does not run to do
so.

### 3.2 NFC recovery

The bootloader writes `Firmware not running` into the tag's firmware record, enables the mailbox and
waits, as long as needed, for a full image (a patch from an empty image), with the messages of
Section 4.7.2; a Start with a base version is refused as a wrong base. It applies the image into the
staging area, checks it as the operational firmware does, answers, and installs it (Section 3.3).
The LED blinks red (Section 4.5).

### 3.3 Install

1. Write `Firmware installing` into the tag's firmware record.
2. Erase the application slot and write the image, the first page last, and check its hash.
3. Erase the staging area's first sector, so the image is not installed again.

The first page is written last, so a power loss leaves the slot invalid; the staged image stays
valid until step 3, so the next start repeats the install.

A 212 KB image takes about 7 s (2 KB page: erase 22 ms, program 42 ms), a 140 KB image about 5 s.
The UART log names each install, recovery and start, with the version.

## 4. Operational firmware

The main CMake target. It runs from the application slot (Section 1), started by the bootloader;
its image, header included, must fit the 212 KB slot, and the build checks this. Debug builds use
-Og: with the update code (Section 4.7) a development build takes 155 KB at -Og, a Release build
(-Os) 137 KB.

### 4.1 Start-up

1. Switch +1V8 and then +3V3_TOF off for 10 ms, then +3V3_TOF and then +1V8 on (hardware Section
   4.6), so a warm reset starts like a power-on.
2. Read the device configuration record and check its CRC, as the NOR has no write protection
   (hardware Section 4.5). Without a valid record the device stops here: it neither joins nor
   counts, and the LED shows steady red (Section 4.5). Format version 1 with at least 25 payload
   bytes is accepted.
3. Read and clear the reset flags, and read the bootloader's count of fast watchdog resets
   (Section 4.6).
4. Disable the tag's mailbox, which clears anything the bootloader's recovery left in it, write
   the firmware's version into the tag's firmware record (Section 2.3.2) if it differs, then
   enable the mailbox (MB_EN, needs VCC) for updates (Section 4.7), retried while RF is busy.
5. Start the join (Section 4.3).
6. While waiting for the join accept, load the VL53L8CX image from the NOR, only if its CRC is
   valid and its ULD version matches the driver in the firmware. The radio and its timers run on
   interrupts, so the image load does not delay the join.
7. Start counting once the image is loaded.
8. Once the join is accepted, send the version uplink and the first uplink (Section 4.3).

A failure in step 6 or 7 sets a fault bit (Section 4.4); the device still joins and reports.

Step 4 also repairs the tag: if the mailbox mode, the GPO setting or the firmware record is missing,
it writes them again, the record with the whole NDEF message; the bootloader's version then appears
after the next start.

### 4.2 Counting

The VL53L8CX ranges continuously in 8x8 mode at 15 Hz. With the sensor at 2.5 m, the head of a
1.7 m tall person passes 0.8 m below it, where the field is 0.66 m wide; at 1.5 m/s it crosses in
about 0.45 s, i.e. in about 7 frames.

The detection algorithm is described in TRACKER.md.

The sensor is mounted on one edge of the doorframe (hardware Section 2.1), so its body is in one of
the two rooms, which the server calls the doorway's inside room. Passages into that room are
inward, those out of it outward. The zone columns facing inward are set in the firmware
(TRACKER.md Section 3).

The counters are 32-bit, cumulative and volatile: no counter state is written to non-volatile
memory, so they start at zero at every start-up, whatever its cause, and at each rejoin (Section
4.3). Each uplink carries the cumulative values. Every start-up and rejoin also starts a new
LoRaWAN session, by which the server recognises the restart (server DESIGN.md "Sensor reports"),
so there is no dedicated reboot indicator.

The device keeps no wall-clock time; the server times the passages by the arrival of the uplink.

### 4.3 LoRaWAN

- LoRaWAN 1.0.4, EU868, Class A; unconfirmed uplinks, ADR on.
- OTAA with the DevEUI and AppKey from the device configuration record and JoinEUI
  0000000000000000, on a self-hosted ChirpStack with its built-in join server.
- Join retries follow the backoff of the LoRaWAN specification, so without a network the device
  may stay joining for hours.
- An uplink is sent right after each join accept. After each uplink, the first change of the
  passage counters, the fault code or the flag "view obstructed" opens a 30 s wait, so a group
  walking through goes into one frame. The next uplink is sent when that wait is over and 5 min have
  passed since the previous uplink, whichever comes later; without a change it is sent 60 min after
  the previous one, so the server can tell a quiet doorway from a silent sensor. After a quiet
  period a passage is reported about 30 s later, in a busy period within 5 min.
- Duty cycle (EU868, 1 % per sub-band): the stack allows each band 36 s of airtime per sliding
  hour. At SF12 the counter uplink takes 1.5 s, so 12 uplinks an hour use 18 s. If the stack
  still reports the band blocked, the firmware waits until it is free and only then builds the
  payload, so each frame carries the current counters. Both payloads fit the 51-byte limit of DR0.
- Application downlinks are ignored for now; the stack handles the MAC commands.

The device detects a lost network from the missing downlinks. With ADR on, a network that keeps
the session answers within 96 uplinks (ADR_ACK_LIMIT 64 plus ADR_ACK_DELAY 32). When the stack's
count of uplinks since the last downlink reaches 96, the device rejoins. This takes 8 h at one
uplink per 5 min, and 4 days at one per 60 min.

The counters restart at zero when the rejoin starts, as the server takes the new session, with its
restarted frame counter, for a reboot (Section 4.2). Passages counted during the rejoin go into the
new session; those not reported before it are lost.

The stack keeps its context, including the DevNonce, in the last MCU flash page (0x0803F000),
written once per join request. LoRaWAN 1.0.4 forbids reusing a DevNonce, so after a full chip
erase ChirpStack refuses joins until the device's DevNonces are flushed.

The uplink uses FPort 1 and is big-endian; once sensors are installed, a changed format takes a new
FPort:

| Bytes | Field |
|---|---|
| 0-3  | Passages inward since start-up or rejoin |
| 4-7  | Passages outward since start-up or rejoin |
| 8    | Fault code: hardware faults, bit mask (Section 4.4); 0 = no fault |
| 9    | View code (Section 4.4): bit 7 = view obstructed, bit 6 = 0 (unused), bits 0-5 = number of blind zones |
| 10-11 | Input voltage (+5V) in mV, measured through the ADC divider before each uplink; 0 if the measurement fails |

After each join accept the device also sends its firmware version (ASCII, at most 32 bytes) on
FPort 2.

The version is in the file `VERSION`, e.g. `1.3.0`, shared by the operational firmware, the
bootloader and the setup firmware. A release is the commit that changes it. Later commits that
change the firmware add their number and the last one, e.g. `1.3.0-2-g1a2b3c4`, and uncommitted
changes `-dirty`, so a development build never reads as a release; commits elsewhere in the
repository leave the version as it is.

### 4.4 Faults and view

| Bit | Component | Fault | Cleared |
|---|---|---|---|
| 0 | P25Q40SH   | Not responding, or the image record invalid or of another ULD version | When an image load succeeds |
| 1 | VL53L8CX   | Not responding or ranging error | When ranging works again |
| 2 | ST25DV04KC | No answer to 3 IC_REF reads over 1 s before an uplink (RF access blocks I2C) | When it answers again |
| 7 | MCU        | The last reset was by the watchdog | 24 h after the reset |

The UART log (Section 4.6) gives the cause. Without a loaded image the VL53L8CX is not started, so
bit 1 stays clear and only the component at fault is reported.

Bit 7 stays set long enough to be noticed, but does not keep the server's fault alarm raised until
the device is next powered off.

On bit 1, or when the P25Q40SH does not respond, the firmware fully resets the sensor, reloads the
image and retries: every minute for 10 attempts, then hourly. An invalid image record is not
retried.

An invalid device configuration record has no bit, as the device cannot join to report it.

The view code (`App/view.c`) reports what the surroundings do to the VL53L8CX, apart from the
hardware faults, as the server sends e-mails only for those. The sensor keeps ranging and counting:

- **View obstructed**: not clear for 5 min, until it is clear (TRACKER.md Section 4.1).
- **Blind zones**: zones without a valid reading in more than a third of the frames of 10 s, e.g.
  from strong sunlight or a dark floor. The tracker does not take them for an obstacle, so only
  this number shows that people may be missed. Zones often flicker, i.e. lose a reading now and
  then: that is not counted. The uplink carries the highest number since the last one sent, so a
  short bad spell shows; 63 also stands for 64. A change triggers no uplink, and without ranging
  (fault bit 0 or 1) nothing is counted. The pilot is to show whether a third is right; bit 6 is
  kept for a limit on the number.

### 4.5 Status LED

The LED patterns are listed for the users in `../docs/user-guide.md` "Checking a sensor by its LED".
In the firmware's terms:

- Orange (red and green together) while joining, green once joined.
- Steady red: no valid device configuration record (Section 4.1), or a VL53L8CX or P25Q40SH fault
  (bits 1 and 0, Section 4.4).
- Alternating with red, 2 s each: another fault bit set (ST25DV04KC, watchdog reset) or the view
  obstructed (Section 4.4); the other colour still shows the join state, as does the 5 Hz blinking
  of an NFC transfer (Section 4.7.2).
- Red blinking: the bootloader's, at 1 Hz while it waits for a full image (Section 3.2), at 5 Hz
  while it receives or installs one (Sections 3.2 and 3.3).

The scheme follows an Ethernet port: a steady light for the state, a short dark blink for activity.
The LED is always lit while the firmware runs, so a dark LED tells a dead board from a working one,
and steady red always means the device does not count. A stopped device stays red until it is
serviced; after a VL53L8CX or P25Q40SH fault the LED returns to the join colour when a retry
succeeds (Section 4.4). The UART log tells the causes apart.

Whenever the device counts, the LED goes dark for 0.5 s for each person counted, so the counting
can be checked at any time. When two people pass together, it goes dark twice, with at least
0.2 s lit in between. The LED thus keeps up with about 1.4 people a second; in denser traffic the
blinks fall behind, and at most 20 are queued. A passage blink takes priority over red.

### 4.6 Watchdog and log

The MCU never enters Stop mode (LOW_POWER_DISABLE in CubeMX), so the main loop runs continuously
and refreshes the IWDG (about 32 s). Fatal errors (Error_Handler, HardFault) stop the refresh. The
LoRaWAN stack's own panic (SMTC_MODEM_HAL_PANIC) only writes a log line and the firmware runs on: it
is in a vendor header without a place for user code. This is accepted.

The firmware reads and then clears the reset flags. A watchdog reset within 10 min of start-up is
fast. An RTC backup register holds a flag set for the first 10 min of each run and the count of fast
resets in a row, both set by the bootloader (Section 3.1); any other reset restarts the count, and
the firmware clears the register after 10 min of running. At the third fast reset in a row, or the
first after an install, the bootloader enters NFC recovery (Section 3.2) instead of starting the
firmware, with the radio and the sensor off. This protects the stack's flash page and the join
backoff.

The UART log (hardware Section 4.4) shows start-up, join, uplinks, faults and each passage. It is
for service only and has no fixed format.

In a development build (CMake option DEVELOPMENT) the tracker also writes one JSON object per
line for tracker_display.py (TRACKER.md Section 9), about 6.3 KB/s of the 11.5 KB/s UART.
The CubeMX trace FIFO is raised to 4 KB, as a full FIFO drops lines; the JSON lines are sent
unformatted, so the 512-byte format buffer stays.

### 4.7 Firmware update over NFC

The Android app (`../android/DESIGN.md`) writes an update into the ST25DV04KC mailbox (fast
transfer mode). The firmware applies it into the NOR staging area as it arrives and checks it; the
bootloader installs it after a restart (Section 3). An update cannot change the ULD version: only
the setup firmware writes the VL53L8CX image record.

The transfer itself needs no authentication: anyone with an NFC phone at a sensor can pause its
counting or install an older signed release. This is accepted, as only an image signed with the
developer's key is installed (Section 4.7.1).

#### 4.7.1 Image

Image, in the application slot and in the staging area alike: a 512-byte header, then the binary,
so the vector table is at 0x0800A200. Little-endian:

| Offset | Size | Field |
|---|---|---|
| 0   | 4   | Magic `ELFW` |
| 4   | 2   | Format version, 1 |
| 6   | 2   | Reserved, 0 |
| 8   | 4   | Binary size in bytes |
| 12  | 32  | Version string (Section 4.3), zero-padded |
| 44  | 64  | SHA-512 of the binary |
| 108 | 64  | Ed25519 signature of bytes 0-107; zero if unsigned |
| 172 | 340 | Zero |

The build writes the header unsigned. The bootloader starts such an image from the application slot,
so a development build runs when flashed over SWD, but installs only a signed image from the staging
area. The release tool (`fw_image.py publish`, README) signs with the developer's key, which stays
on the developer's computer; the bootloader and the firmware hold the public key and check the
signature with Monocypher's Ed25519 option, which matches the Python `cryptography` package the tool
signs with. The build takes the public key from the file named by the CMake option `FW_SIGNING_KEY`,
by default the development key `dev.pub`.

#### 4.7.2 Transfer

Every transfer is a detools sequential patch (bsdiff algorithm, heatshrink compression with window
8 and lookahead 7): from the previous release's image, or from an empty image for a full image, so
one format and one code path serve both. Measured: the 120 KB Release image gives a 104 KB full
patch, and a change adding an 8 KB module a 14 KB patch. The firmware reads the old image from its
own application slot and writes the new one to the staging area.

Messages, at most 249 bytes (Android's 253-byte NFC-V request less the Write Message overhead),
little-endian:

| Message | Bytes | Content |
|---|---|---|
| Start, from the phone  | 1, 4, 4, 32, 32 | 0x01, transfer ID (random per update), patch size, new version, base version (empty for a full image) |
| Data, from the phone   | 1, 4, n | 0x02, offset in the patch, up to 244 bytes of the patch |
| Start answer           | 1, 1, 4 | 0x81, status: 0 ready, 1 wrong base version, 2 too large, 3 NOR error; offset to continue at |
| Result                 | 1, 1    | 0x82, status: 0 accepted, 1 invalid patch, 2 wrong hash or signature, 3 NOR error |

- A Start with a new transfer ID erases the 212 KB an image can take (53 sectors, tSE 16 ms
  typical, about 1 s) and answers offset 0. A Start with the current transfer ID, after a lost
  connection, answers the offset of the first byte not yet received, where the phone continues;
  once all has arrived, the offset of the last Data, which the phone sends again for the Result.
- A base version other than the firmware's own is refused; the app then sends the full image.
- The phone writes each message without checking first whether the mailbox is free, which is about
  10 % faster. While the previous message is unread the tag refuses the new one, and the phone
  writes it again once the mailbox is free.
- A message that arrives before the answer to the previous one went out (the phone lost the sensor
  and returned) replaces that answer: the tag refuses the answer while the message is unread.
- Data at another offset than expected is ignored: the phone repeats a message whose response
  was lost.
- After the last byte the firmware reads the staged image back, checks its hash and signature,
  and answers. When accepted, it restarts 2 s later, so the phone can read the answer first; the
  bootloader then installs the image.
- The firmware touches the tag over I2C only after the GPO pulse of a phone message, and answers
  only a Start and the last Data: while I2C accesses the tag, it answers RF commands with error 0Fh
  and an Inventory not at all, and Android's presence check is one Inventory, so Android would
  drop the tag.
- During a transfer the firmware pauses ranging (its frame reads share I2C2 with the tag),
  cancels the NFC check (Section 4.4), keeps LoRa on and blinks the LED (Section 4.5); ranging
  resumes 3 s after the last message. The patch state, a page buffer and the message buffer live
  in SRAM2.

Measured with a throughput test build (since removed): 2.7 kB/s, 256 KB in 95 s
without resends, also with an uplink inside the transfer; with ranging running, the phone lost the
connection after a few seconds. A full image takes about 50 s (120 KB in 49 s with the app), a
typical patch a few seconds.
