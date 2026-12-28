# Design

The Android app for installing and maintaining the sensors over NFC (top-level `README.md`).
Firmware: `../firmware/DESIGN.md`; server: `../server/DESIGN.md`.

## 1. Use

Each phone is first paired with the museum's server: the staff scan the QR code on the web
interface's "Android app" page, which also logs the app in (Section 3.1). The phone stays paired;
when its login ends, they log in again. The app needs an administrator account on the server.

With a paired phone the staff do three jobs, each starting with a tap of the sensor:

- **Install or replace a sensor**: assign it to its doorway.
- **Remove a sensor**: unassign it.
- **Update the firmware**: write the latest release to the sensor.

A sensor that is not at hand, such as a lost one, is unassigned on the web instead.

The steps at the doorway are in `../docs/installation.md` "Installing the sensors". They rely on the
app in two ways: it reads the tag of a sensor without power, so a new sensor is assigned before it
is powered, and it shows the age of the last report, so a second tap confirms that the server
receives the sensor, also after a firmware update.

The staff work on a ladder, holding the phone to a sensor mounted above a doorway. So the app needs
few steps and large controls, and the phone has to stay still only during a firmware update.

## 2. Installation

The app needs a phone with NFC and Android 8.0 or newer. It is not in Google Play. The developer
publishes each version in the server's package, as a signed APK with an index,
`app/index.json`:

```json
{
  "version": "1.1.0",
  "file": "entrylens-1.1.0.apk",
  "sha256": "c81e...7a2d"
}
```

Beside them, `app/entrylens.apk` is always the latest version, which the staff install from the web
interface's "Android app" page (server DESIGN.md "Android app", `../docs/installation.md`
"Installing the sensors"). The developer registers the app and its release key with Google's
developer verification, as phones refuse apps from unverified developers.

The app then updates itself. It reads this index with the firmware index (Section 4.2); when the
version is newer than its own, the main screen shows the button "Update the app to 1.1.0" below the
title, with a second line "After download the app will close, open it again". It is not installed
without the button, as that closes the app, perhaps while the staff work with a sensor; starting a
sensor's update cancels the app's.

- The app downloads `file` from the server, checks its `sha256` and hands it to Android, which
  installs it over the old version and keeps the login. The button shows "Downloading 1.1.0" with
  the percentage and a bar below, then "Installing 1.1.0". The app closes, and the staff open it
  again.
- The first time, the staff must allow Entrylens to install apps: the button then opens Android's
  setting for it instead, and "Allow Entrylens to install apps, then update again" is shown below
  the button. Android may close the app when the setting is changed.
- Android asks for confirmation: before Android 12 at every update, later usually never.
- Android accepts only an APK signed with the same key, so nobody else can replace the app through
  the server, and the developer keeps the release key safe. It also refuses a lower `versionCode`,
  which the build makes from the version.
- When it fails, the reason is shown below the button: the download ("The download failed: ..." or
  "No connection to the server at <address>"), or what Android says ("Android refused the update:
  ...").

## 3. Screens

The title of every screen is "Entrylens", with the site's name below it in the hints' small grey
text, or the server's address if the site has no name.

### 3.1 Login

Shown at the first start and when the session has ended. The app is the same for every server, with
nothing set at build time: the server's address comes from the QR code (Section 3.1.1).

- **At the first start**, with no server address yet: only the "Scan the code" button.
- **Later**: the fields for the user's name and password, and "Scan the code" as the other way to
  log in. Above them, the site's name and the server's address, as the name is only what the
  scanned code said.

Both have the hint "On a computer, open the Entrylens web page and choose 'Android app' at the
bottom", and the app's version at the bottom of the screen ("Version 1.1.0").

In messages, the site's name from the code stands before the server's address: "Town Museum
(entrylens.example.org)". The messages below write both as <address>.

The session lasts as the server allows (`session_idle_days`, `session_max_days`); then the staff
type the name and password or scan a new code. Logout is in the main screen's menu; it is at once,
and the server is told if it can be reached.

The login screen shows in red why a login failed: "Wrong name or password", "Too many attempts: try
again in <n> s", "Needs an administrator account", "No connection to the server at <address>", or a
problem with the scanned code (Section 3.1.1). A session that ends while the app is in use gives
"The session has ended: log in again". The upload itself needs no session: the app does not ask the
server during one, so a session that ended is found after it.

The phone stores only the server's address, the site's name and the session's cookie. A typed name
and password, or a scanned one-time code, are used for the one login request and never stored or
logged. Logout and the session's end delete only the cookie. Android's backup and its copying to a
new phone are off for the app, so the login stays on the phone; a new phone is paired again.

Every request sends `Origin` with the server's address, as the server refuses requests from other
sites (server DESIGN.md "Access control").

#### 3.1.1 Login code

The QR code holds a JSON text in UTF-8:

```json
{
  "entrylens": 1,
  "site": "Town Museum",
  "server": "https://entrylens.example.org",
  "code": "Jx0v...Qk4"
}
```

- `entrylens`: the version of this format; it also tells the code from any other QR code.
- `site`: the site's name from the server's settings (`title`), as the web interface shows it.
  The app only displays it; after a change on the server, the phone shows the new name from the next
  scan.
- `server`: the address of the web page that showed the code, without a path. The API and the
  downloads (`/app/`, `/firmware/`) are both there.
- `code`: a one-time code, valid for 2 minutes by the server's clock, so the phone's does not
  matter; it logs in the administrator who showed it (server DESIGN.md "App login code").

The app scans the code itself, with the camera permission and the scanner screen of the bundled
library ZXing Android Embedded, so the code does not pass through another app. It checks the format
and the address before it contacts the server, then logs in with `POST /login/code`; the session is
like one of a typed password.

Anyone can make a code with the museum's name and the address of a server that then asks for the
password. So before the app contacts a server it is not paired with, it asks "Connect to this
server?" with the address, "It must be the address of the web page that shows the code", and the
buttons "Connect" and "Cancel". A code of the paired server needs no question.

The app stores the address and the name only after the login succeeds, so a failed scan leaves the
phone as it was.

A code of another server moves the phone to that server: the old session's cookie, firmware index
and files are deleted. Each login keeps its own cookie, so a late request to the old server never
carries the new one. The firmware files are kept in a folder per server, so another server's are
never sent to a sensor. To change the server while logged in, log out and scan.

| Problem | Message |
|---|---|
| Another QR code | "Not an Entrylens code" |
| A newer format | "Update the app to use this code" |
| Not an `https://` address | "The server's address is not secure (HTTPS)" |
| No camera permission | "Allow the camera to scan the code", with a button to the app's settings |
| Code expired or used | "This code was already used or has expired. Scan the new one." |
| Server not reached | "No connection to the server at <address>" |

Only debug builds accept plain `http://` addresses, for the development server.

### 3.2 Main screen

Before a tap: "Hold the phone to a sensor", with a line below: "Keep the back of the phone on the
sensor for a moment to read its parameters", and when offline a red "No connection to the server at
<address>", or the server's message if it answered with an error. In its place, when needed:

- "Turn on NFC", with a button to the settings, or "This phone has no NFC".
- "Hold the phone still and tap again", when the phone left the sensor too soon.
- "Not an Entrylens sensor", with "Hold the phone to an Entrylens sensor" below, for a tag that
  holds no Entrylens TR005 record.

While the app is in front, it alone gets the tags (Android's reader mode). Android refuses or ends
this without telling the app, so it is requested again after NFC was turned off and on, and after a
camera was closed: many phones stop NFC while the camera is open, e.g. for the QR code.

At each tap the app reads the tag, the doorways from the server and the firmware index (Section
4.2). The values stay until the next tap, so the phone can be taken away to read them. Meanwhile the
app, while in front, loads the doorways again every 10 s, so a first report or a lost connection
shows without another tap, and retries the firmware index and files while one is missing. Below the
title, "Hold the phone to a sensor to re-read", then:

- **Sensor**: its DevEUI, from the tag's TR005 record, also when the sensor has no power.
- **Doorway**: a list box set to the doorway that has this DevEUI on the server, or "Not assigned".
- **Last report**, from the server: how long ago the doorway's last sensor report arrived ("20 s
  ago"), or "No report yet"; "Not assigned" without a doorway, a dash when offline.
- **Firmware**: its version, from the tag, also when the sensor has no power; "Unknown" before the
  sensor first starts, "Installing" during an install, "Not running" (red) while the bootloader
  waits for a firmware (Section 4.3).
- The Update button (Section 3.2.2); after an upload its result, in the line below the firmware's
  version (Section 3.3).
- **Bootloader**: its version, from the tag, as text only: the bootloader is not updated over NFC.

Without a network connection, the doorway shows "Offline"; the rest works, the update with the files
downloaded before.

Every state has a line below its value, so the staff know what it means or what to do: in red when
something is wrong, else in a lighter grey than the labels:

| State | Line |
|---|---|
| No power | "No power: the sensor neither counts nor reports" |
| Offline | "No connection to the server at <address>: retrying" (red) |
| Not assigned | "Choose the doorway where the sensor is mounted" |
| A refused request | the server's message (red) |
| No report yet | "The sensor reports once it has power and has joined the network" |
| Installing | "Tap the sensor again when its LED is steady green" |
| Firmware not running | "The sensor does not count: install the firmware" (red) |
| Firmware unknown | "No version yet: the sensor writes it when it first starts" |
| No firmware index | "No firmware downloaded: <why>" (red) |
| Its file missing | "Firmware <version> is not downloaded yet: <why>" (red) |
| Update without power | "An update needs the sensor powered" below the disabled button (red) |

The <why> tells an unreachable server from a failed download: "no connection to the server at
<address>", or "no firmware release is published on <address>", "the server answered
<code>", "<file> is damaged"; "loading" before the first attempt.

#### 3.2.1 Doorway assignment

The list box offers every doorway and "Not assigned". Labels give the rooms in the direction in,
outside room to inside room: "B -> A", or "-> A" from the outside corridor (shown with an arrow
character, written here as "->"); the sensor is mounted in the inside room, A. Doorways connecting
the same rooms are told apart by their note (server DESIGN.md "Rooms and doorways"), shown below the
rooms in the hints' grey. Choosing another entry reassigns the sensor at once:

- another doorway: its DevEUI is set to this sensor, after clearing the old doorway's. If it has a
  sensor already, the app first asks "<doorway> has the sensor <DevEUI>. Replace it with this one?
  That sensor is then not assigned."
- "Not assigned": the old doorway's DevEUI is cleared.

The list box then shows the server's state again, so a failed request is visible; a wrong choice is
undone by choosing the old entry.

#### 3.2.2 Update

The button opens the upload screen (Section 3.3). It is shown when the file to send is downloaded,
but not during an install:

- "Update to <version>" when the latest release differs from the installed version, a development
  build included, or the installed version is unknown.
- "Install firmware" when the firmware is not running.
- "Reinstall <version>", outlined, when the sensor runs the latest release. It sends the full image;
  the bootloader installs it only if it differs from the installed image (another build with the
  same version), otherwise the sensor just restarts.

It is disabled while the tag reports no supply (VCC_ON in EH_CTRL_Dyn), as the mailbox needs it.

### 3.3 Upload screen

Opened by the Update button, laid out like the main screen (the title, then labels with values and
hints):

- **Firmware**: "Updating to <version>" or "Reinstalling <version>"; for an update with the full
  image the hint "The full image, as no patch fits the installed version".
- **Status**: "Hold the phone still", or after a lost connection "Hold the phone to the sensor
  again"; the upload then continues where the sensor got to. Another sensor shows "This is another
  sensor" and is not written to. The hint "Keep the back of the phone on the sensor until the end".
- **Sent**: a progress bar, the size sent of the total ("40 / 104 kB"), and as a hint the throughput
  in kB/s and the time left.
- In debug builds also a hint with the counts: mailbox checks (MB_CTRL_Dyn reads), refused messages
  (mailbox full) and requests sent again after no response.
- Cancel, back to the main screen; so does the Back button.

The sensor enables the tag's mailbox when it starts, but any phone can turn it off, without a
password. If it is still off after 2 s, the app turns it on, so the sensor needs no restart; it does
not do so earlier, as a starting sensor keeps the mailbox off while it writes the tag.

The screen stays on. After the last message the sensor checks the image and answers within about a
second. The app then returns to the main screen, without reading the tag again, with the result in
the line below the firmware's version, in red unless the sensor accepted the image or the user
cancelled:

- "Updated to <version>. Tap the sensor again when its LED is steady green.", or "Reinstalled
  <version>. ..." The sensor restarts to install it; the firmware version still shows the old
  version until the next tap.
- "The update was cancelled", "The sensor refused the update: <reason>", or "The update failed:
  <reason>" when the sensor stops answering or is not ready for updates, with the Update button to
  try again. The reason stays when the same sensor is read again, as Android often reports the tag
  again right after a failure; the next update or another sensor clears it.

If the downloaded file turns out damaged, the upload does not start: the main screen shows "The
release file is damaged: it is downloaded again".

## 4. Updates

The firmware's side is in firmware DESIGN.md Section 4.7.

### 4.1 Releases

The developer publishes each release in the server's package (server DESIGN.md "Build and
deployment"), with an index, `firmware/index.json`, both written by the release tool (firmware
README "Releasing"):

```json
{
  "version": "1.3.0",
  "full": {
    "file": "entrylens-1.3.0.update",
    "size": 104090,
    "sha256": "9f2c...e01a"
  },
  "patches": [
    {
      "from": "1.2.0",
      "file": "entrylens-1.2.0-1.3.0.update",
      "size": 14414,
      "sha256": "4b7d...c9f3"
    }
  ]
}
```

- `version`: the latest release. Versions are compared as text, so the index, the tag and the
  server's sensor status use the same string.
- `full`: its signed image, as a detools patch from an empty image. `patches`: a detools patch from
  the previous release, which gives the same signed image. All sensors run the same firmware, so one
  patch covers them; a sensor missed in the last round gets the full image.
- `size` and `sha256` check the download; the sensor trusts only the signature in the image.

### 4.2 Downloads

The app reads the firmware index at its start, after login and at every tap, as a session can last
weeks; Caddy's ETag makes an unchanged index a short `304`. It downloads every listed file it does
not have, together a few hundred KB, so it need not know the installed versions beforehand, and
deletes the files no longer listed. Without a network it uses the last index and files.

At the sensor it sends the patch whose `from` is the installed version, otherwise the full image: a
patch takes a few seconds, the full image about 50 s (firmware DESIGN.md Section 4.7). If the
sensor refuses the patch's base version, the app sends the full image instead, without asking.

### 4.3 Failed update

The sensor keeps its installed firmware until the new image is checked, so a failed or cancelled
update is simply repeated; it starts again from the beginning.

The install after the restart takes at most about 7 s, while the LED blinks red fast and the tag
shows "Installing".

A sensor whose firmware does not start or keeps being reset waits in the bootloader (firmware
DESIGN.md Section 3), its LED blinking red slowly: the app shows the firmware "Not running", and the
Update button, as "Install firmware", sends the full image. After an update this shows within about
40 s (the watchdog's 32 s and the install), while the staff are still at the sensor.

A firmware that runs but cannot receive an update needs a reflash over SWD (firmware DESIGN.md
Section 2.4), so each release's update receive is tested on a bench sensor before rollout (firmware
README "Releasing", step 4).
