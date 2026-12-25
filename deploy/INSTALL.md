# Installation

This document describes the recommended way to put Entrylens into operation at a museum, step by
step, including the security hardening. It holds everything needed for the installation.


## Overview

Only the Entrylens server is public. The gateway, with an embedded LoRaWAN network server, stays in
the museum's private network:

```
 museum's private network                      internet

 sensors --LoRaWAN--> gateway with  --HTTPS--> Entrylens server <--HTTPS-- web interface
                      network server           (behind Caddy)   <--HTTPS-- Android app
```

- The gateway connects to the Entrylens server, never the reverse, so the museum's firewall needs no
  port open from the internet. The network server must not be reachable from there.
- The LoRaWAN keys are only in the network server and the station's `keys.csv`, not on the Entrylens
  server.
- The web interface and the app work from any network; only setting up the gateway and its network
  server needs a computer in the museum's network.
- The Entrylens server accepts only reports with the token shared with the network server. They must
  be sent over HTTPS, to keep the token secret.


## 1. Before you start

- **Rooms to count**: a room is counted only if every doorway into it has a sensor; the occupancy
  of a room with an unequipped doorway is wrong.
- **Entrylens server**: a public Linux machine with Debian 13 or newer, a public DNS name, and an
  SSH login with a key.
- **E-mail**: a separate mailbox for sending the alarms, with a login to its SMTP server; the
  password is stored on the Entrylens server. Somebody must read it, as replies and undeliverable
  e-mails go there.
- **Gateway**: a LoRaWAN EU868 gateway with an embedded network server, or with a separate one, in
  the museum's private network (Section 3). The network server must be able to send the sensors'
  reports over HTTPS. The museum's network must let them out to the Entrylens server, and must not
  be the visitors' Wi-Fi.
- **Power at each doorway**: a 5 V SELV supply rated 500 mA to 2 A, and a two-wire cable of up to
  20 m with 0.33 mm2 (22 AWG) copper conductors; no copper-clad aluminium.
- **Sensors**: built and set up in production, with a few spares, and the file `keys.csv` from
  there, which holds each sensor's DevEUI and LoRaWAN key: keep it private and backed up.
- **The Entrylens package**: `entrylens_<version>_amd64.deb`, [built](README.md#release-process) on
  the developer's computer.
- **Phones**: the staff who will install and maintain the sensors use their own phones, with NFC,
  Android 8.0 or newer and a screen lock.
- **Museum IT**: backs up the database and monitors the Entrylens server (Section 2.3).


## 2. Entrylens server

The steps start from a freshly installed Debian. From the internet only two ports are reachable: SSH
(22) for the administration, and Caddy (443) for HTTPS. Other applications may share the Entrylens
server, each with its own site in Caddy.

### 2.1 Debian

1. The steps use your own login with `sudo`, not `root`. If one of them is missing, add it as `root`
   (`su -`), then log in as `<login>`:
   - no `sudo`, as when Debian was installed with a password for `root`: `apt install sudo` and
     `adduser <login> sudo`;
   - only a `root` login, as from some hosting providers: first `adduser <login>`, then the same,
     and put your public SSH key into `/home/<login>/.ssh/authorized_keys`, owned by `<login>`.
2. Allow SSH login only with a key, and not as `root`. Check first that you can log in as `<login>`
   with your key and use `sudo`, or you lock yourself out:

   ```sh
   sudo tee /etc/ssh/sshd_config.d/10-entrylens.conf <<'EOF'
   PasswordAuthentication no
   PermitRootLogin no
   EOF
   sudo systemctl reload ssh
   sudo sshd -T | grep -E '^(passwordauthentication|permitrootlogin)'    # both must show "no"
   ```
3. Install the updates and the components, all from Debian's packages. When the installation of
   Postfix asks, choose "Satellite system" and accept the other defaults; Section 2.5 sets the rest.

   ```sh
   sudo apt update
   sudo apt full-upgrade
   sudo apt install caddy fail2ban postfix libsasl2-modules sqlite3 sudo ufw unattended-upgrades
   ```
4. Set the museum's time zone, as occupancy restarts at local midnight:
   `sudo timedatectl set-timezone Europe/Prague`.
5. `unattended-upgrades` installs the security updates by itself. Let it also restart the Entrylens
   server at night when an update needs it:

   ```sh
   sudo tee /etc/apt/apt.conf.d/52entrylens <<'EOF'
   Unattended-Upgrade::Automatic-Reboot "true";
   Unattended-Upgrade::Automatic-Reboot-Time "04:00";
   EOF
   ```
6. Restart the Entrylens server, as step 3 may have installed a new kernel: `sudo reboot`.

### 2.2 ufw

The firewall: refuses all incoming connections except to the two ports.

```sh
sudo ufw allow 22/tcp
sudo ufw allow 443/tcp
sudo ufw enable
sudo ufw status verbose
```

- Entrylens does not need port 80. If another site on the Entrylens server does, e.g. to redirect
  HTTP to HTTPS, allow it too: `sudo ufw allow 80/tcp`.
- Open the same ports in the hosting provider's firewall, if it has one, and no others.
- Outgoing connections stay allowed; some hosting providers block port 587 (e-mail) until asked.
- If the administrators have a fixed address, allow SSH only from there: instead of the first line,
  `sudo ufw allow from <address> to any port 22 proto tcp`.

### 2.3 Entrylens

The application itself, with its database.

1. Copy the package into `/tmp` on the Entrylens server and install it:
   `sudo apt install /tmp/entrylens_<version>_amd64.deb`. It also brings the Android app and the
   sensors' firmware, which the phone downloads from the Entrylens server.
2. Edit `/etc/entrylens.toml`, whose comments explain every value. Most can stay as they are; set or
   review:
   - the site's name and the sensor status limits;
   - the token shared with the LoRaWAN network server: generate it with `openssl rand -hex 32`, and
     set it in `[chirpstack]` in quotes: `token = "3f9c...e71a"`. The network server gets the same
     one in Section 3;
   - in `[alarm]`: the `recipients`; the address of the mailbox as the sender (`from`); and the
     `link` to the web interface. The SMTP server is already set to Postfix (Section 2.5);
   - if the museum's network has a fixed public address, `allow = ["<address>"]` in `[chirpstack]`,
     so that the sensor reports are accepted only from there. If the address ever changes, the
     reports are refused, and the log shows the new address. If the Entrylens server has an AAAA
     record and the museum's network has IPv6, add the gateway's own IPv6 address, which must be
     fixed too: `allow = ["<address>", "<IPv6 address>"]`.
3. Apply the settings: `sudo systemctl restart entrylens`. Then check that
   `sudo systemctl status entrylens` shows "active (running)". With a mistake in the settings, it
   shows "activating (auto-restart)" instead, as the Entrylens server tries again every 5 seconds,
   and the log lines below say what is wrong. Correct the settings and repeat this step.
4. Add the users: viewers for the wall screen and the staff, administrators for those who set up the
   rooms and the sensors. Give each person their own account, and remove it when they leave.
   The commands ask for a password of at least 12 characters:

   ```sh
   sudo -u entrylens entrylens user add <name>            # a viewer
   sudo -u entrylens entrylens user add <name> --admin    # an administrator
   sudo -u entrylens entrylens user remove <name>         # when the person leaves
   ```

   As `root` without `sudo`: `runuser -u entrylens -- entrylens user add <name> --admin`.
5. Hand over to the museum's IT:
   - a daily backup of the database, copied off the Entrylens server. The command works while
     Entrylens runs. Keep the file private, as in `/root`, because it holds the password hashes:

     ```sh
     sudo sqlite3 /var/lib/entrylens/entrylens.db ".backup /root/entrylens.db"
     ```
   - restoring a backup. The logins in it are deleted, as some may have been ended since, e.g. a
     lost phone's; repeat the later changes of users and passwords:

     ```sh
     sudo systemctl stop entrylens
     sudo rm -f /var/lib/entrylens/entrylens.db-wal /var/lib/entrylens/entrylens.db-shm
     sudo install -o entrylens -g entrylens -m 640 <backup> /var/lib/entrylens/entrylens.db
     sudo -u entrylens sqlite3 /var/lib/entrylens/entrylens.db \
         "DELETE FROM sessions; DELETE FROM login_codes;"
     sudo systemctl start entrylens
     ```
   - a private copy of `/etc/entrylens.toml`, which holds the token;
   - monitoring of `/livez` and `/readyz` over HTTPS (e.g. in Zabbix): both answer with status 200
     while the Entrylens server works;
   - new versions of Entrylens, which are not installed automatically: install the new package as in
     step 1. It keeps the settings and the database.

### 2.4 Caddy

The reverse proxy: serves the web interface over HTTPS, and the downloads of the Android app and the
firmware.

1. Point the Entrylens server's DNS name to its public address: an A record, and an AAAA record only
   if it is reachable over IPv6.
2. Add the site to `/etc/caddy/Caddyfile`, with the Entrylens server's DNS name:

   ```
   entrylens.example.org {
       @downloads path /app/* /firmware/*
       handle @downloads {
           root * /usr/share/entrylens
           file_server
       }
       handle {
           reverse_proxy 127.0.0.1:8080
       }
   }
   ```
3. Apply it: `sudo systemctl reload caddy`. Caddy then gets a certificate from Let's Encrypt and
   renews it by itself. With port 80 closed, the log may show a failed attempt over it before the
   one over port 443, and the address must be entered with `https://`.
4. Check that `https://<name>/` opens without a warning. If not, the log says why there is no
   certificate: `sudo journalctl -u caddy`.
5. Check what listens to the outside: `sudo ss -tlnp` shows any service but SSH and Caddy only on
   `[::1]` or an address starting with `127.`.

### 2.5 Postfix

Takes the alarm e-mails from Entrylens and passes them on to the SMTP server of the mailbox; if that
is unavailable, it tries again.

1. Set it up, only for the Entrylens server's own e-mails and with an encrypted, checked connection:

   ```sh
   sudo postconf -e 'inet_interfaces = loopback-only' \
       'relayhost = [smtp.example.org]:587' \
       'mydestination = $myhostname, localhost' \
       'smtp_tls_security_level = secure' \
       'smtp_sasl_auth_enable = yes' \
       'smtp_sasl_password_maps = texthash:/etc/postfix/sasl_passwd' \
       'smtp_sasl_tls_security_options = noanonymous'
   sudo install -m 600 /dev/null /etc/postfix/sasl_passwd
   sudo nano /etc/postfix/sasl_passwd    # [smtp.example.org]:587 <user>:<password>
   sudo systemctl restart postfix
   ```
2. If the mailbox's address is in a domain of your own, set the MX, SPF and DKIM records from the
   mailbox's provider in the domain's DNS, and a DMARC record. Without them the alarms may be
   refused or end up in spam.
3. Send a test: `printf 'Subject: Test\n\nTest\n' | sudo sendmail -f <sender> <recipient>`. The log
   shows `status=sent`, or why not: `sudo journalctl -t postfix/smtp`. Check that it arrived, not in
   spam, and that the `Authentication-Results` in its headers show `pass` for SPF, DKIM and DMARC.

### 2.6 fail2ban

Bans the addresses of repeated failed logins in the firewall: 10 within 10 minutes, for an hour. The
Entrylens package brings the settings; on Debian, SSH is protected without further settings.

1. If the museum's network has a fixed public address, shared by the gateway, the wall screen and
   the staff, exempt it, so that mistyped passwords never cut the museum off. The Entrylens server
   still throttles the failed logins.

   ```sh
   sudo tee /etc/fail2ban/jail.d/entrylens.local <<'EOF'
   [entrylens]
   ignoreip = <address>
   EOF
   sudo systemctl restart fail2ban
   ```

   If the Entrylens server has an AAAA record and the museum's network has IPv6, add that network,
   as each device has its own address: `ignoreip = <address> <IPv6 network>`, e.g. `2001:db8::/48`.
2. Check that it is active: `sudo fail2ban-client status entrylens`.


## 3. Gateway and ChirpStack

The steps are for the SenseCAP M2 Multi-Platform (EU868) with its built-in ChirpStack; with another
gateway or a separate network server with ChirpStack, only the first one differs. That one follows
Seeed's [Quick Start](https://wiki.seeedstudio.com/quick_start_with_M2_MP/) and
[LNS Configuration](https://wiki.seeedstudio.com/SenseCAP_m2_LNS_config/).

- **No HTTPS on the M2**: its built-in ChirpStack sends only over plain HTTP, so step 2 does not
  work with it. In operation, use a network server that can send over HTTPS, as a separate
  ChirpStack can; over plain HTTP, anybody on the way could read the token and send false reports
  with it.
- **Only ChirpStack**: so far, the Entrylens server understands only the reports of ChirpStack, not
  those of other network servers.

1. Set up the gateway:
   - Place it indoors, centrally among the doorways and away from large metal objects, so that its
     radio reaches every sensor. Connect the antenna before the power, then the Ethernet cable (PoE
     802.3af also powers it); a cable is more reliable than Wi-Fi. The indicator on the top shows
     solid green once it is connected to the internet.
   - Find its IP address in the router and open it in a browser on the same network. The user name
     and password are on the gateway's label. Without access to the router, hold the button for 5 s
     until the indicator blinks blue slowly, join the Wi-Fi `SenseCAP_XXXXXX` (password `12345678`)
     and open `192.168.168.1`.
   - Change the password, and that of the Wi-Fi hotspot. Install the latest firmware from Seeed.
   - LoRa > Channel Plan: region EU868; Save & Apply.
   - LoRa > LoRa Network: mode "Local Network Server", the rest as it is; Save & Apply. ChirpStack
     starts in about a minute.
   - Open ChirpStack at `http://<gateway's address>:8080`, log in as `admin` with the password
     `admin`, and change that password. Under Network Server > Regions, check that EU868 is shown.
   - In ChirpStack, add the gateway with the EUI from its label, and check that it is shown as
     online. Add an application for the sensors.
2. In the ChirpStack application, open the tab "Integrations" and add the HTTP integration:
   - Set the payload encoding to JSON.
   - Set the event endpoint URL to `https://<Entrylens server's DNS name>/api/v1/chirpstack`. It
     must start with `https://`, as the token must not be sent unencrypted.
   - Add a header with the key `Authorization` and the value `Bearer <token>`, with the token from
     `/etc/entrylens.toml` but without its quotes, e.g. `Bearer 3f9c...e71a`.
3. Create a device profile for the sensors:
   - Region EU868, LoRaWAN MAC version 1.0.4, regional parameters revision RP002-1.0.4.
   - OTAA; Class A only (no Class B or C).
   - The default ADR algorithm.
   - No payload codec: the Entrylens server decodes the payload itself.
4. Register every sensor, the spares included, with the device profile:
   - the DevEUI: `dev_eui` in `keys.csv` (it is also on the sensor's NFC tag);
   - the JoinEUI: `0000000000000000`;
   - the OTAA key (AppKey): `app_key` in `keys.csv`. Take only sensors with the `result` `PASS`.
5. Check the whole way to the Entrylens server with one sensor on the desk, before any is mounted:
   follow its log with `sudo journalctl -u entrylens -f` and power the sensor. Within a few minutes
   it shows "joined", then "report ignored, no doorway has this DevEUI", which is right at this
   point. Unplug the sensor again. Otherwise:
   - "ChirpStack ... event refused" or "not a JSON ... event": the log says what is wrong with the
     token, the address or the payload encoding.
   - Nothing, but ChirpStack shows the join on the device's page: check the integration's address,
     and the gateway's way out over HTTPS.
   - Nothing in ChirpStack either: check the sensor's keys, the region and the antenna.


## 4. Rooms and doorways

In the web interface, as an administrator, under Configuration:

1. Add the rooms, each with an occupancy threshold if it should warn of crowding.
2. Add the doorways, each with its inside and outside room, or the outside corridor. The inside
   room is the one the sensor will be mounted in (Section 5). Give doorways that connect the same
   rooms a note, e.g. "north door". Leave the DevEUI empty; the app sets it.

A doorway's rooms cannot be changed once it has counted, so check them before the sensors are
powered.

The first doorway without a sensor raises the fault alarm within a minute: check that its e-mail
reaches every recipient. If not, the log of Postfix says why (`sudo journalctl -t postfix/smtp`), or
that of Entrylens (`sudo journalctl -u entrylens`). The alarm stays raised, without another e-mail,
until every sensor has reported without a fault for an hour.


## 5. Sensors

### 5.1 Each phone, once

The phone uses the account of the person it belongs to, who must be an administrator.

1. On a computer, that person logs in to the web interface and opens "Android app" at the bottom of
   the page.
2. Install the app on the phone from the address shown there.
3. Scan the QR code with the app, check that the Entrylens server's address it shows is that of the
   web page, and choose "Connect". This pairs the app with the Entrylens server and logs it in as
   that person.

The login ends after 14 days without use, and after 90 days in any case (by default). The app then
asks for the name and password, or a new scan of the QR code.

If the app later shows "Update the app to <version>" at the top, tap it before working on the
sensors: the app updates itself from the Entrylens server. The first time, allow Entrylens to
install apps when Android shows the setting.

If a phone is lost, end its login: `sudo -u entrylens entrylens user passwd <name>` on the Entrylens
server sets a new password for its owner and ends all their logins.

### 5.2 Each doorway

1. Mount the sensor at about 2.5 m, centrally on the lower rear edge of the head jamb, opposite the
   door leaf, with 15 mm wide double-sided adhesive tape. The room the sensor is in is the
   doorway's inside room; without a door leaf either edge may be used. The aperture must not get
   direct sunlight.
2. Before connecting power, tap the sensor with the phone and choose its doorway. The tag reads
   without power; the Entrylens server ignores the reports of a sensor no doorway has.
3. Connect power. The LED is orange while the sensor joins the network, then steady green.
4. Tap the sensor again: the last report should be a few seconds old. If the sensor was powered
   before it was assigned, unplug and plug it in again first.
5. If the app offers "Update to <version>", update the firmware, then tap again once the LED is
   steady green.
6. Walk through the doorway: the LED goes dark for half a second for each person counted. The
   next report, within 5 minutes, shows the passage on the doorway's page in the web interface:
   walking into the inside room counts as in.

Test outside opening hours: the test passages stay in the statistics, and count in the occupancy
until midnight.


## 6. Wall screen (optional)

1. Place the screen where the staff already are, connected to the museum's network.
2. Open the web interface in a browser in full-screen kiosk mode, started automatically with the
   computer, and log in as a viewer; the login does not end while the page is open.
3. Turn off the screen saver, display sleep and automatic updates that restart the computer during
   opening hours.
4. Check that the Monitoring page shows the total and the rooms; while it cannot reach the Entrylens
   server, it shows a red warning box.


## 7. Final check and handover

1. Under Configuration, check that every doorway has a sensor and none is highlighted: no fault, a
   recent report, sufficient voltage, the released firmware.
2. Walk a known number of people through every doorway in both directions, also two side by side,
   and compare the counts on the doorway's page. Do it outside opening hours (Section 5.2).
3. Check that the fault alarm has cleared: an hour after the last sensor works, the Entrylens
   server's log says "fault alarm cleared".
4. Hand over to the staff: their accounts, the app on their phones, the spare sensors, whom to call
   when a sensor fails, and the meaning of its status LED:

   | LED | Meaning |
   |---|---|
   | Steady green | Counting, connected to the network |
   | Steady orange | Counting, connecting to the network |
   | Dark for half a second | One person counted |
   | Green or orange alternating with red, 2 s each | Counting, but a fault was detected |
   | Steady red | Not counting: a fault, or the sensor not set up |
   | Green or orange blinking fast | Receiving a firmware update from the phone; counting pauses |
   | Red blinking slowly | Waiting for a firmware from the phone |
   | Red blinking fast | Receiving or installing a firmware; do not switch off |
   | Off | No power |
