# User guide

This guide describes how to use and maintain an installed Entrylens. The installation is described
in the [installation guide](installation.md).


## Understanding the system

### How people are counted

A small sensor above each doorway looks down and measures distances, without taking images, and
counts the people who pass under it in each direction. It needs only power: it reports its counts by
radio to a gateway in the museum, whose software, ChirpStack, sends them over the internet to the
Entrylens server.

The server adds up who entered and who left each room, shows the result in a web interface, and
sends an e-mail when a room gets crowded or a sensor fails.

### User roles

Everybody logs in with their own account, which has one of two roles:

- A **viewer** [watches the occupancy](#watching-the-occupancy).
- An **administrator** can also [add rooms and doorways](#adding-rooms-and-doorways), and install
  and [maintain the sensors](#maintaining-the-sensors) with an Android app.

The accounts themselves are [managed](#managing-users) on the server, by whoever [maintains the
server](#maintaining-the-server).


## Watching the occupancy

### Seeing how many people are inside

Open the server's address in a browser and log in. The Monitoring page shows the **occupancy** of
each room, i.e. those who entered since midnight less those who left, and the **total occupancy** of
all rooms. A passage shows after about 30 seconds, in a busy doorway within 5 minutes; the page
updates by itself. If a red box "Not updated since ..." stays for more than a few minutes, the
numbers are old: [the internet or the server is down](#the-internet-or-the-server-is-down).

Everybody counts, also the staff, guided tours and the cleaning. The occupancy is an estimate, as
small errors add up during the day and [the numbers become wrong](#the-numbers-are-wrong).

### Estimating the number of visitors

The **entries today** of the room that visitors enter first are the best estimate. They are not
exact, as who comes back is counted again. The **room entries today**, next to the total, are the
lowest and the highest entries of a room.

### Looking at the history

The chart shows today, or other days chosen above it. The thick black line is the total occupancy.
Each room has its own colour, which also marks its numbers in the list of rooms: a solid line is its
occupancy, a dashed line with a dot for each day its daily entries, with the scale on the right. A
range longer than a month shows each day's highest occupancy and its entries.

Click a number in the list of rooms, or the total, to show or hide its line; a room shows either its
occupancy or its entries.

### Responding to a crowded room

A large group of people in a room may need extra support. When a room is over its threshold, set
when [adding the room](#adding-rooms-and-doorways), the page therefore shows a **red bell**, and a
**warning sign** next to the room's occupancy, and the **occupancy alarm** e-mail names the crowded
rooms. Look at the room before sending somebody, as the [number may be
wrong](#the-numbers-are-wrong).

The e-mail is sent once: while the alarm lasts, another crowded room sends none. The alarm ends,
without an e-mail, when no room has been crowded for an hour.

### Responding to a failed sensor

The **red bell** also shows when a sensor has failed, and a **red number** next to a room's name
tells how many of its doorways are affected; the [room's numbers may be
wrong](#the-numbers-are-wrong). The **fault alarm** e-mail names the doorways whose sensor has a
fault, sends no reports, or is missing. It is sent once as well, and the alarm ends when all sensors
have worked for an hour.

[Check the sensor by its LED](#checking-a-sensor-by-its-led), or let an administrator [check it in
the web interface](#checking-the-sensors-in-the-web-interface).


## Solving problems

### The numbers are wrong

The sensors miss or miscount a few people in a hundred. These errors add up, so the occupancy drifts
during the day and can even become negative, until it starts from 0 again at midnight. When the
museum is open past midnight, those still inside are no longer counted, and the occupancy becomes
negative as they leave.

Nothing warns about it. A negative occupancy, or one above 0 when the museum is empty in the
evening, tells how large the drift is.

Larger errors have another cause:

- **One room is always too high or too low**: one of its doorways does not count, or counts the
  wrong way. Walk through each into the room where its sensor is mounted; the next report on the
  doorway's page must show it as "In". If it shows "Out", the sensor is on the wrong side of the
  door frame or on the wrong doorway: [correct the doorway](#correcting-a-doorway).
- **Only at some times of the day**: probably [the sensor has blind
  zones](#the-sensor-has-blind-zones), because the sun shines into its view.
- **Passages when nobody is there**: something moves under the sensor and [obstructs the
  view](#the-view-is-obstructed). If you find nothing, tell the developer the doorway and the times.
- **The day does not start at midnight**: the server has the wrong time zone. Correct it in
  [Debian](installation.md#debian) and restart Entrylens.

### The view is obstructed

A sensor needs a clear view of the floor under it, a square of about 2 x 2 m. Things with edges or
thin parts, such as a ladder, a plant or a railing, confuse it, and so do people who stay there.
After 5 minutes the sensor reports "View obstructed". It goes on counting, but perhaps wrongly.

The LED alternates with red, and the web interface shows the red bell and "View obstructed". No
e-mail is sent.

Look for what is new under the sensor and remove it, or move the sensor a little. Then leave the
view empty for two minutes. If the LED does not become steady, unplug the sensor and plug it in
again.

### The sensor has blind zones

The sensor divides its view into 64 small squares, called **zones**, each about 25 x 25 cm on the
floor, and measures the height of what is in each. A zone is blind when it often gives no reading,
e.g. because of strong sunlight or a very dark material. One hardly matters, as a person covers
several, but with more of them people may be missed.

Only the page of the doorway shows the number of blind zones.

If there is more than one, look for dark or shiny things and patches of sunlight under the sensor.
Remove or shade them, or move the sensor a little.

### The sensor hardware fails

With some faults, the sensor does **not count**, and its LED is steady red. It mostly tries to
recover by itself:

- The distance sensor does not measure ("Distance sensor").
- The memory, or the data in it that the distance sensor needs, is damaged ("Flash memory or sensor
  image").

With another, the sensor **goes on counting**, and its LED alternates with red:

- The NFC tag, through which the phone reaches the sensor, failed ("NFC tag").

In both cases the web interface shows the red bell, and on the Configuration page the fault as named
above, and the fault alarm e-mail is sent.

If the LED is steady red, unplug the sensor for 10 seconds, and [replace it](#replacing-a-sensor) if
it is red again after a minute. If the NFC tag failed and the fault stays, replace the sensor when
convenient.

### The sensor firmware stops

When the firmware stops, the sensor restarts it by itself and goes on counting; only the passages
not reported yet are lost. The LED alternates with red and the web interface shows the red bell and
"Restarted by the watchdog" for 24 hours, and the fault alarm e-mail is sent.

When the firmware does not start again, the sensor does not count, and its LED blinks red slowly. A
sensor that was never set up does not count either; its LED is steady red. Neither sends reports, so
the red bell and the e-mail come after 6 hours.

If "Restarted by the watchdog" returns, tell the developer. If the LED blinks red slowly, [install
the firmware](#updating-the-sensor-firmware). Replace a sensor that was never set up.

### A sensor has no power

People pass uncounted, and the passages not reported yet are lost. The LED is off. When no report
has come for 6 hours, the web interface shows the red bell, and the fault alarm e-mail is sent.

With too low a voltage, because of a weak supply or a long or thin cable, the sensor may restart or
stop. Only the Configuration page warns about it, by the voltage in red.

Check the supply and the cable. If the LED is off although the sensor has power, replace the sensor.

### A sensor has no network

The gateway is down, or one sensor does not reach it. The sensor goes on counting, and its next
report brings the passages up to date. Only after a long time are some lost: after 96 reports
without an answer, i.e. 8 hours in a busy doorway and 4 days in a quiet one, the sensor joins the
network again and counts from zero.

The LED stays green until then, and is orange while the sensor is joining. When no report has come
for 6 hours, the web interface shows the red bell, and the fault alarm e-mail is sent. When the
gateway is down, more and more sensors are shown as failed, but the e-mail is sent only for the
first of them.

If all sensors have no network, check the gateway and its power. A new gateway needs all sensors
[registered](installation.md#registering-the-sensors); then unplug each and plug it in again, so
that it joins at once. If only one has none, it may not be registered in ChirpStack, or the radio
signal is too weak there: [trace its reports](#tracing-a-sensors-reports).

### The internet or the server is down

The occupancy is not updated meanwhile, but the sensors go on counting, and their next reports bring
the passages up to date. Nothing is lost, but the history shows these passages late.

When the server or your own internet connection is down, the page does not open or shows the red box
"Not updated since ...". While the server is down, it sends no e-mails, so the museum's IT should
[monitor it](installation.md#backup-and-monitoring).

When only the gateway has no internet, or the server refuses its reports, e.g. because their token
(a shared password) does not match, the page opens, but no sensor reports, which shows after 6
hours, as when [a sensor has no network](#a-sensor-has-no-network). The LEDs stay green.

If the page does not open, try it from another network, e.g. on a phone without the museum's Wi-Fi.
If it opens there, the cause is the museum's network, or a ban after failed logins; otherwise it is
the server: [check the web interface](#checking-the-web-interface). If the page opens but no sensor
reports, check the gateway's internet connection, then [trace the
reports](#tracing-a-sensors-reports).

### The alarm e-mails do not arrive

The mailbox or the server's e-mail relay does not work, or the e-mails end up as spam. Nothing warns
about it, except a red bell without an e-mail. That is normal, though, for an [obstructed
view](#the-view-is-obstructed), or while an earlier alarm of a [crowded
room](#responding-to-a-crowded-room) or a [failed sensor](#responding-to-a-failed-sensor) still
lasts.

To find the cause, [check the alarm e-mails](#checking-the-alarm-e-mails).


## Maintaining the sensors

A sensor shows its state in three ways: by its LED, in the web interface, and in the Android app,
which also assigns and updates it. Work on the sensors when nobody passes: meanwhile people are not
counted, and a sensor that restarts loses the passages it has not reported yet.

### Checking a sensor by its LED

The light on each sensor shows whether it is counting and connected, and whether errors occurred:

- **Steady green**: counting and connected.
- **Steady orange**: counting, but [not connected](#a-sensor-has-no-network); normal for a few
  minutes after power-on.
- **Dark for half a second**: one person was counted.
- **Green or orange alternating with red**: counting, but [the view is
  obstructed](#the-view-is-obstructed), [the hardware failed](#the-sensor-hardware-fails) or [the
  firmware stopped](#the-sensor-firmware-stops).
- **Steady red**: not counting, because [the hardware failed](#the-sensor-hardware-fails) or [the
  firmware stopped](#the-sensor-firmware-stops).
- **Off**: [no power](#a-sensor-has-no-power).

During a [firmware update](#updating-the-sensor-firmware):

- **Green or orange blinking fast**: receiving the firmware; counting pauses.
- **Red blinking fast**: receiving or installing the firmware. Do not switch it off.
- **Red blinking slowly**: not counting, waiting for a firmware.

### Checking the sensors in the web interface

The Configuration page, opened with the gear on the Monitoring page, lists the doorways and shows in
red what needs attention. Look there from time to time, as not everything sends an e-mail:

- **Fault**: [the view is obstructed](#the-view-is-obstructed), [the hardware
  failed](#the-sensor-hardware-fails) or [the firmware stopped](#the-sensor-firmware-stops).
- **Voltage** below 4.5 V: check the [sensor's power](#a-sensor-has-no-power).
- **Firmware** not the latest: [update it](#updating-the-sensor-firmware).
- **Last passage** over 24 hours ago: normal when the museum is closed; otherwise walk through and
  check that the LED goes dark.
- **Last report** over 6 hours ago: the sensor has [no power](#a-sensor-has-no-power) or [no
  network](#a-sensor-has-no-network), or the [internet or the server is
  down](#the-internet-or-the-server-is-down).

These limits can be changed in the [settings](#changing-the-settings). The page of a doorway, opened
with its edit button, lists the passages and blind zones of each report; that of a room, on the
"Rooms" tab, its occupancy over time.

### Using the app

The Android app is for work at the doorway: it shows the state of a sensor, [assigns it to its
doorway](#assigning-a-sensor-to-a-doorway), and [updates its
firmware](#updating-the-sensor-firmware). It needs a phone with NFC, [set up for
it](#setting-up-or-blocking-a-phone), and an administrator account.

Hold the back of the phone to a sensor, and the app shows its doorway, last report and firmware. The
app also updates itself: when it offers "Update the app to ...", tap that before working on the
sensors.

**Nothing happens at a sensor.** Turn on NFC, unlock the phone and move it slowly over the sensor;
its antenna is often near the camera. A thick case may be in the way.

**"Not assigned"**: choose the sensor's doorway. If the list is empty, add the doorways in the web
interface first; the app does not create them.

**"Offline"** or **"No connection to the server"**: open the server's address in the phone's browser
to see whether the phone or the server is the cause.

**"No firmware downloaded"**: the message tells why. The phone needs the internet for the download,
but not at the sensor. If the update button cannot be tapped, the sensor has no power.

**The login fails**: the app needs an administrator account, and a code from the "Android app" page
works only once and for two minutes.

### Assigning a sensor to a doorway

The server counts the passages of a sensor for the doorway it is assigned to. Hold the phone to the
sensor, which needs no power for this, and choose the doorway in the app. "B -> A" leads from room B
into room A, where the sensor is mounted.

If the doorway already has another sensor, the app asks whether to replace it; the other one is then
not assigned. If the sensor has power already, unplug it and plug it in again, so that it reports at
once.

### Replacing a sensor

The spare sensors are ready to use; only a newly built one must first be [registered in
ChirpStack](installation.md#registering-the-sensors). At a new doorway, [install the
sensor](installation.md#each-doorway) instead.

1. [Assign the spare to the doorway](#assigning-a-sensor-to-a-doorway), before it has power. This
   also unassigns the old sensor.
2. Swap the sensors: mount the spare in the same place, on the same side of the door frame, and plug
   it in.
3. When its LED is steady green, walk through: it goes dark for half a second. Then hold the phone
   to it: the last report should be recent. If the app offers an update, [update the
   firmware](#updating-the-sensor-firmware).

Until the spare has reported, the doorway counts as failed, so a fault alarm e-mail may come. Label
the old sensor with what was wrong.

### Removing a sensor

Hold the phone to the sensor and choose "Not assigned" in the app. If the sensor is lost or cannot
be read, open the page of its doorway in the web interface instead, and empty "Sensor DevEUI", which
holds the sensor's unique number.

The doorway counts as failed until it gets another sensor.

### Updating the sensor firmware

With the sensor powered, tap "Update to ..." or "Install firmware", and hold the phone still on the
sensor until the end: a few seconds, or about a minute for the full image. If the connection is
lost, hold the phone to the sensor again. When the LED is steady green, read the sensor once more:
it shows the new version. If the update fails, repeat it; the sensor keeps its old firmware until
the new one is complete.


## Configuring the system

### Adding rooms and doorways

Rooms and doorways are [added and edited](installation.md#rooms-and-doorways) on the Configuration
page. A room can have a threshold, above which it counts as crowded. A doorway leads from an outside
room, or the corridor, to its inside room, where the sensor is mounted. A new doorway into a counted
room needs a sensor at once, as without it the room's occupancy is wrong. A room can be deleted when
no doorway uses it.

### Correcting a doorway

> [!IMPORTANT]
> Once somebody has walked through a doorway, it cannot be deleted, nor its rooms changed.

If the sensor was assigned to the wrong doorway, [assign it to the right
one](#assigning-a-sensor-to-a-doorway) in the app; the passages counted so far stay with the first
one. If the inside and the outside room are swapped, move the sensor to the other side of the door
frame, unless the door leaf is in the way. Other wrong rooms cannot be repaired: before the opening,
[start over](#starting-over-with-an-empty-database); later, ask the developer.

If a doorway is no longer used, leave its sensor in place and powered. Without one, it counts as
failed and keeps the fault alarm raised.

### Managing users

Users are [added and removed](installation.md#users) on the server. To list them, or to set a new
password when one is forgotten:

```sh
sudo -u entrylens entrylens user list
sudo -u entrylens entrylens user passwd <name>
```

A new password also ends all logins of the user.

### Setting up or blocking a phone

Each phone is [set up](installation.md#each-phone-once) once. If the server gets another address,
log out of the app and scan the code again. When somebody loses theirs, [set a new
password](#managing-users) for them, which ends the phone's login.


## Maintaining the server

The commands in this guide need a login on the server, with `sudo`.

### Backing up

The [daily backup](installation.md#backup-and-monitoring) is set up during the installation; the
same command makes one at any time. Do not copy the database file itself,
`/var/lib/entrylens/entrylens.db`, while Entrylens runs, as part of the data is in its `-wal` and
`-shm` files. Removing the package keeps the database. Keep the sensors' `keys.csv` too.

### Restoring a backup

```sh
sudo systemctl stop entrylens
sudo rm -f /var/lib/entrylens/entrylens.db-wal /var/lib/entrylens/entrylens.db-shm
sudo install -o entrylens -g entrylens -m 640 <backup> /var/lib/entrylens/entrylens.db
sudo -u entrylens sqlite3 /var/lib/entrylens/entrylens.db \
    "DELETE FROM sessions; DELETE FROM login_codes;"
sudo systemctl start entrylens
```

Here `<backup>` is the backup file. The logins in it are deleted, as some may have been ended since,
e.g. a lost phone's: everybody logs in again. Repeat the later changes of users, passwords, rooms
and doorways.

To move Entrylens to another machine, [install the server](installation.md#installing-the-server)
there with the same version of the package, copy `/etc/entrylens.toml`, and restore a backup made
after stopping the old one.

### Upgrading

A package brings the server, the app and the sensors' firmware together. Make a backup, keep the
package installed now, and install the new one as in step 1 of installing
[Entrylens](installation.md#entrylens). It keeps the settings and the database, and restarts
Entrylens; check that `sudo systemctl status entrylens` shows "active (running)".

Then update the app on each phone, and [update the firmware](#updating-the-sensor-firmware) of the
sensors where the Configuration page shows it in red: one first, the others when it has counted well
for a day.

### Returning to the previous version

Install the previous package and [restore the backup](#restoring-a-backup), as an older server
refuses a database that a newer one has changed. Until then it does not start.

> [!WARNING]
> The passages since the upgrade are lost.

```sh
sudo apt install --allow-downgrades /tmp/entrylens_<previous version>_amd64.deb
```

### Changing the settings

`/etc/entrylens.toml` holds the settings, and its comments explain them. Apply a change with
`sudo systemctl restart entrylens`. The file holds the token and any SMTP password, so only `root`
and the server can read it.

If the server gets another DNS name, change it in all these places:

- the DNS record, and the site's name in the settings of [Caddy](installation.md#caddy),
  `/etc/caddy/Caddyfile`;
- `link` in `/etc/entrylens.toml`, for the alarm e-mails;
- the event endpoint URL in ChirpStack, for [sending the
  reports](installation.md#sending-the-reports-to-entrylens);
- the museum's monitoring;
- each phone, to be [set up](#setting-up-or-blocking-a-phone) again, and the wall screen.

### Reading the logs

```sh
sudo journalctl -u entrylens -f        # Entrylens, as it comes
sudo journalctl -u caddy               # the HTTPS proxy and its certificate
sudo journalctl -t postfix/smtp        # the e-mails sent
```

The Entrylens log shows the logins, the alarms, and every event from ChirpStack:

- `login as "admin" from 203.0.113.9 failed`: many of them mean that somebody guesses passwords. The
  server slows the attempts down, and fail2ban bans the address.
- `<DevEUI> (doorway 3): joined, <address>`: the sensor connected to the network. Frequent joins
  point to its power supply or a weak radio link.
- `<DevEUI> (doorway 3): inward 12, outward 9, fault 0, 0 blind zones, 4950 mV`: a report, with the
  totals since the sensor joined. The first one after a join says `new session`, the first one of a
  newly assigned sensor `first report`; counting starts from that.
- `report ignored, no doorway has this DevEUI`: the sensor is not assigned to a doorway.
- `ChirpStack ... event refused: ...`: with the reason, such as `wrong token`.

### Checking the web interface

**The page does not open.** The address must start with `https://`. If the page opens from nowhere,
look at the state and the log of Caddy, the HTTPS proxy in front of Entrylens:

```sh
sudo systemctl status caddy
sudo journalctl -u caddy
```

If it opens only from another network, fail2ban may have banned the museum's address for an hour
after failed logins. To see the bans, and to end one:

```sh
sudo fail2ban-client status entrylens
sudo fail2ban-client set entrylens unbanip <address>
```

**"HTTP ERROR 502"** means that Entrylens does not run. `sudo systemctl status entrylens` shows why:

- A message with `/etc/entrylens.toml` and a line number: correct the settings and restart
  Entrylens.
- `migration ... was previously applied but is missing`: a newer version has used the database.
  Install that one, or restore a backup.
- `migration ... was previously applied but has been modified`: the database is from a test version
  before the first release. [Start over](#starting-over-with-an-empty-database).
- `users with their name as password`: [set other passwords](#managing-users).

**"too many failed logins, try again later"**: wait 15 minutes; a new password does not shorten it.

### Tracing a sensor's reports

If the LED is orange for more than an hour, the sensor does not reach the network. Check in
ChirpStack that it is registered with the key from `keys.csv`, and how strong the signal of its
neighbours is.

If the LED is green, follow the [Entrylens log](#reading-the-logs), unplug the sensor and plug it in
again:

- `no doorway has this DevEUI`: assign the sensor with the app.
- `event refused`: with `wrong token`, set the same token in [Entrylens](installation.md#entrylens)
  and in ChirpStack, for [sending the reports](installation.md#sending-the-reports-to-entrylens).
  When the museum's public address has changed, correct `allow` in `/etc/entrylens.toml` and
  `ignoreip` in `/etc/fail2ban/jail.d/entrylens.local`, and restart `entrylens` and `fail2ban`.
- Nothing: look at the sensor's page in ChirpStack. If its reports are there, check the HTTP
  integration and the gateway's way to the internet.

### Checking the alarm e-mails

An e-mail is sent only when the alarm is raised, for a [crowded room](#responding-to-a-crowded-room)
or a [failed sensor](#responding-to-a-failed-sensor). To see when that was, search the log:
`sudo journalctl -u entrylens | grep alarm`. It also shows `no [alarm] recipients set`, if the
settings name nobody, or `cannot send the ... alarm e-mail`, if Postfix does not run. Otherwise the
log of Postfix shows whether the mailbox's server took the e-mail; if it did, look into the
recipient's spam.

### Logging more detail

To log also the requests of the web pages and the app, and the raw events from ChirpStack:

```sh
sudo mkdir -p /run/systemd/system/entrylens.service.d
printf '[Service]\nEnvironment=RUST_LOG=info,entrylens=debug,tower_http=debug\n' |
    sudo tee /run/systemd/system/entrylens.service.d/debug.conf
sudo systemctl daemon-reload
sudo systemctl restart entrylens
```

To end it, delete `debug.conf` and repeat the last two commands, or restart the machine.

### Limiting how long the logs are kept

The logs hold the users' names and the addresses they logged in from. The oldest entries are deleted
only when the logs take too much space; for a fixed time, set e.g. `MaxRetentionSec=3month` in
`/etc/systemd/journald.conf` and restart `systemd-journald`.

### Starting over with an empty database

> [!CAUTION]
> This deletes the rooms, the doorways, all passages and all users, e.g. after the tests; the
> settings stay. Make a backup first if anything may be needed again.

```sh
sudo systemctl stop entrylens
sudo sh -c 'rm -f /var/lib/entrylens/entrylens.db*'
sudo systemctl start entrylens
```

Then add the [users](installation.md#users), [rooms and
doorways](installation.md#rooms-and-doorways) again, log in on the wall screen and with the app, and
assign every sensor with the app. ChirpStack needs no change.
