# Entrylens

Entrylens is a build-it-yourself people counter for museums and exhibitions. It provides:

- **People counting**: counts everyone entering and leaving each room, even two side by side,
  targeting 95 % accuracy.
- **Current occupancy**: shows how many people are in each room and in total, on a wall screen,
  computer, tablet or phone.
- **Crowding warnings**: highlights rooms over their occupancy limit and warns by e-mail.
- **Room statistics**: keeps each room's daily entries and occupancy history; entries into the
  first room estimate the daily visitors.
- **Any room layout**: supports any number of rooms and doorways, set up in the web interface.
- **Discreet installation**: a small sensor above each doorway needs only a power cable, no data
  wiring.
- **Simple operation**: besides the sensors, needs only a gateway with a built-in LoRaWAN server
  and one small Linux server running a web server and a single program.
- **Easy maintenance**: flags failed sensors on screen and by e-mail; staff update and replace
  sensors themselves using an Android app and NFC.
- **Visitor privacy**: no cameras; nothing that identifies a visitor is recorded.
- **Secure access**: only staff with a login see the data, from anywhere.
- **Low cost, no lock-in**: open hardware and software, no subscription; a sensor costs about
  USD 40 to build.

A sensor above each doorway counts the people passing in and out and reports the counts over
LoRaWAN to a [ChirpStack](https://www.chirpstack.io/) network server. The Entrylens server stores
them, calculates the occupancy of each room and shows it in a web interface. A maintenance
Android app assigns each sensor to its doorway and updates its firmware over NFC.

Commercial people counters mostly use stereo cameras or thermal sensors and claim 98 to 99 %
accuracy, but cost ten times as much or more per doorway, often with a software subscription.
Entrylens gives up a few percent of accuracy for a fraction of the cost, provided someone at the
museum can build and run it.

![Visualization](hardware/Entrylens.png)

## Hardware

The sensor uses a VL53L8CX time-of-flight sensor and a RAK3172 (STM32WLE5) LoRaWAN module.

- **Distance sensing**: 8x8 zones looking down over a 45 degree field of view; no images.
- **LoRaWAN radio**: EU868, with an antenna board inside the enclosure.
- **Update storage**: 4 Mbit flash memory for firmware updates.
- **Status LED**: red and green, visible through a light pipe.
- **Dynamic NFC tag**: the DevEUI read by a phone (TR005), also when the sensor is unpowered;
  firmware updates from the Android app.
- **Protected power input**: 5 V (3.5 to 5.5 V) over a cable up to 20 m; survives reversed
  polarity and up to 9 V; reports its input voltage.
- **Compact enclosure**: an 85 x 40 mm cylinder with no protruding parts; taped to the head jamb
  at about 2.5 m.

The design is described in [DESIGN.md](hardware/DESIGN.md) and the parts in
[components/](hardware/components/) (one file per part).

The electronics are designed in [EasyEDA Pro](https://pro.easyeda.com) with assistance from
Claude Code (Anthropic), [pcba-design-skills](https://github.com/Keitark/pcba-design-skills), and
[pcb-checklist](https://github.com/azonenberg/pcb-checklist).

The enclosure is designed in [FreeCAD](https://www.freecad.org).

The PCB can be manufactured through [JLCPCB](https://jlcpcb.com), and the enclosure through
[JLC3DP](https://jlc3dp.com/). The reproduction cost is about USD 40 per unit in a batch of about
20 units.

## Firmware

The operational firmware runs on every installed sensor:

- **People counting**: tracks the people below the sensor and counts them in each direction.
- **LoRaWAN reporting**: EU868 Class A with OTAA; passage counts, fault code and input voltage sent
  30 s to 5 min after a passage, and hourly when quiet.
- **Status indicator**: shows the join state and faults, and blinks briefly for each person
  counted.
- **Self-monitoring**: reports component faults, restarts a failed distance sensor, recovers from a
  hang by a watchdog reset, and rejoins a lost network.
- **Firmware updates**: signed images over NFC from the Android app; a failed update can be
  repeated.

The status LED of an installed sensor shows what it is doing:

| LED | Meaning |
|---|---|
| Steady green | Counting, connected to the network |
| Steady orange | Counting, connecting to the network |
| Dark for half a second | One person counted |
| Green or orange alternating with red, 2 s each | Counting, but a fault was detected (NFC tag, or a restart by the watchdog in the last 24 h) |
| Steady red | Not counting: distance sensor or memory fault, or the sensor not set up |
| Green or orange blinking fast | Receiving a firmware update from the phone; counting pauses |
| Red blinking slowly | Firmware not running; waiting for a firmware from the phone |
| Red blinking fast | Receiving or installing a firmware; do not switch off |
| Off | No power, or the board not programmed |

The setup firmware runs once on each new board, in production:

- **Board test**: checks every component, including the distance sensor against a target; the LED
  shows pass or fail.
- **Provisioning**: gives each sensor a DevEUI and its own LoRaWAN key, writes the DevEUI to the
  NFC tag and logs the key for ChirpStack.

Building, flashing and setting up a board are described in [README.md](firmware/README.md), the
design in [DESIGN.md](firmware/DESIGN.md), and the people counting algorithm in
[TRACKER.md](firmware/TRACKER.md).

## Server

The server is a single Rust application with a React web interface and an embedded SQLite
database, running on Linux:

- **Occupancy calculation**: entries minus exits of each room since midnight.
- **Alarms**: raised, with an e-mail, when a room gets crowded or a sensor fails or goes silent;
  cleared after a quiet period.
- **Monitoring page**: one summary page for a wall screen, with the total, warnings, rooms and
  history chart; adapts to phones and tablets.
- **Configuration**: rooms with thresholds and doorways with their sensor's DevEUI, edited by
  administrators.
- **Sensor status**: fault, input voltage, firmware version, last passage and last report, with
  faulty, silent, idle, low-voltage and outdated sensors highlighted.
- **Live updates**: open pages update as reports arrive, over server-sent events.
- **API**: lets other programs read the counts and set up rooms and doorways; JSON over HTTPS,
  described by OpenAPI.
- **Security**: viewer and administrator roles, users managed from the command line, Argon2id
  passwords, login throttling with fail2ban.
- **Deployment**: a `.deb` package for Debian, everything else from standard Debian packages; one
  settings file, one database file; health checks.

Operation is described in [README.md](server/README.md), the requirements and architecture in
[DESIGN.md](server/DESIGN.md).

The server runs behind an HTTP proxy such as [Caddy](https://caddyserver.com/), which adds HTTPS and
serves the app and firmware downloads. The server receives the sensor reports through the HTTP
integration of a [ChirpStack](https://www.chirpstack.io/) network server, with any LoRaWAN EU868
gateway. A gateway with ChirpStack built in, such as the
[SenseCAP M2 Multi-Platform](https://www.seeedstudio.com/SenseCAP-Multi-Platform-LoRaWAN-Indoor-Gateway-SX1302-EU868-p-5471.html),
needs no separate network server.

## Android app

An Android phone app for installing and maintaining the sensors over NFC:

- **Server pairing**: one generic app for every installation, paired with the museum's server by
  scanning a QR code.
- **Doorway assignment**: reads a sensor's DevEUI and assigns the sensor to its doorway on the
  server, at installation and at replacement.
- **Firmware updates**: downloads a signed firmware image from the server and writes it to a
  sensor, with progress and result.

It needs a phone with NFC and Android 8.0 (2017) or newer, so an old phone is enough.

Building is described in [README.md](android/README.md), the design in
[DESIGN.md](android/DESIGN.md).

## Deployment

An installation needs a public Debian server, a LoRaWAN gateway with ChirpStack in the museum's
network, a mailbox for the alarms, and a 5 V supply at each doorway:

1. Build the sensors and set them up, with a few spares.
2. Install the server, and add the rooms and doorways in its web interface.
3. Set up the gateway, and register the sensors in its ChirpStack.
4. Mount the sensors and assign each to its doorway with the Android app.
5. Check the counts by walking through every doorway.

The deployment steps, including the security hardening, are described in detail in
[INSTALL.md](deploy/INSTALL.md). Building the server's package is described in
[README.md](deploy/README.md).

## License

Hardware design files are licensed under [CERN-OHL-W v2](https://cern-ohl.web.cern.ch).

The software and firmware are licensed under the
[Mozilla Public License 2.0](https://mozilla.org/MPL/2.0/), except the code of STMicroelectronics
and Semtech in `firmware/cubemx/`, which keeps its own licences
([LICENSE.md](firmware/cubemx/LICENSE.md)).

The [icon](https://uxwing.com/increasing-users-icon/) is licensed under the
[uxwing License](https://uxwing.com/license/).
