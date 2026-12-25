# Entrylens Application Server

The application server stores the passages counted by Entrylens sensors and provides a web interface
with the occupancy of the rooms, entry statistics and the status of the sensors. See
[DESIGN.md](DESIGN.md) for the system. For development without sensors, there is
[demo data](#demo-data). Licensed under the
[Mozilla Public License 2.0](https://mozilla.org/MPL/2.0/).


## Installation

The installation on a server, with the HTTPS proxy, is described step by step in
[deploy/INSTALL.md](../deploy/INSTALL.md) Section 2.

The `.deb` package ([building](../deploy/README.md#release-process)), for Debian 13 or
newer, installs the server as the systemd service `entrylens`, running as the user `entrylens`,
enabled and started on installation; [Files](#files) lists what it uses. The server listens on
`127.0.0.1:8080` only: a reverse proxy on the same host serves it over HTTPS.

### Users

Every user logs in. A viewer sees the Monitoring page; an administrator also the Configuration
pages. The users are managed only on the server, as the user `entrylens`; the commands ask for the
password (at least 12 characters) on the terminal:

```sh
sudo -u entrylens entrylens user add <name>            # a viewer
sudo -u entrylens entrylens user add <name> --admin    # an administrator
sudo -u entrylens entrylens user passwd <name>         # new password; ends their sessions
sudo -u entrylens entrylens user remove <name>         # also ends their sessions
sudo -u entrylens entrylens user list
```

As `root` without `sudo`, write `runuser -u entrylens --` instead of `sudo -u entrylens`. Do not run
the commands as `root` itself, which could leave files that the server cannot write to.


## Configuration

`/etc/entrylens.toml` ([TOML](https://toml.io/)); all keys are optional, unknown keys stop the
server. The installed file has the defaults below written out, except for the SMTP server: it is
set to a mail server on the same host.

| Key        | Default                             | Description                                  |
|------------|-------------------------------------|----------------------------------------------|
| `listen`   | `"127.0.0.1:8080"`                  | Address and port of the web interface        |
| `database` | `"/var/lib/entrylens/entrylens.db"` | SQLite database file                         |
| `title`    | `"Entrylens"`                       | Name of the site, shown as "Entrylens / Name" |

The `[monitoring]` section sets when the Configuration page highlights a doorway's sensor; without
a report for `no_report_hours`, it also counts as failed in the Monitoring warnings and the fault
alarm:

| Key                | Default | Description                               |
|--------------------|---------|-------------------------------------------|
| `no_passage_hours` | `24`    | Hours without a detected passage          |
| `no_report_hours`  | `6`     | Hours without a sensor report             |
| `min_voltage`      | `4.5`   | Lowest acceptable input voltage, in volts |

ChirpStack sends the sensors' events to the server with its HTTP integration. In the ChirpStack
application, add the HTTP integration with:

- Payload encoding: JSON
- Event endpoint URL: `https://entrylens.example.org/api/v1/chirpstack`
- Header `Authorization` with the value `Bearer <token>`, the token from the `[chirpstack]`
  section

The `[chirpstack]` section:

| Key     | Default | Description                                                                 |
|---------|---------|-----------------------------------------------------------------------------|
| `token` | -       | Secret that ChirpStack sends with each event; events without it are refused |
| `allow` | `[]`    | The only addresses ChirpStack may send from, e.g. `["192.0.2.10"]`; empty for any |

The token must have at least 32 characters: generate it with e.g. `openssl rand -hex 32`.

The `[http]` section:

| Key                 | Default       | Description                                                                  |
|---------------------|---------------|------------------------------------------------------------------------------|
| `secure_cookies`    | `true`        | Session cookie over HTTPS only, and HSTS; off only without HTTPS              |
| `trusted_proxy`     | `"127.0.0.1"` | The reverse proxy, whose `X-Forwarded-For` gives the client's address        |
| `session_idle_days` | `14`          | Days after which an unused login ends                                        |
| `session_max_days`  | `90`          | Days after which every login ends                                            |

The `[alarm]` section sets up the alarms and their e-mails; without recipients the alarms are only
logged:

| Key                       | Default      | Description                                                    |
|---------------------------|--------------|----------------------------------------------------------------|
| `recipients`              | `[]`         | Who gets the e-mails, e.g. `["staff@museum.example"]`          |
| `from`                    | -            | Sender, e.g. `"Entrylens <entrylens@museum.example>"`          |
| `smtp_server`             | -            | Host name of the SMTP server                                   |
| `smtp_tls`                | `"starttls"` | `"starttls"` (port 587), `"tls"` (465), or `"none"` (25), only for a relay on the same host or network |
| `smtp_port`               | of `smtp_tls` | Port of the SMTP server                                       |
| `smtp_user`, `smtp_password` | -         | Login at the SMTP server, if it needs one                      |
| `link`                    | -            | Address of the web interface, linked from the e-mails; needed with recipients |
| `occupancy_clear_minutes` | `60`         | Minutes every room must stay at or below its threshold before the occupancy alarm clears |
| `fault_clear_minutes`     | `60`         | Minutes every sensor must report without a fault before the fault alarm clears |

The configuration file holds the SMTP password and the ChirpStack token: it is readable only by
root and the server (mode `640`).

`ENTRYLENS_CONFIG` names another configuration file; `ENTRYLENS_DOWNLOADS` another folder than
`/usr/share/entrylens` with the released firmware, whose version the sensors should run; `RUST_LOG`
(default `info`, set in the systemd unit) the log level. Occupancy is counted from midnight in the
server's time zone (`timedatectl`).


## Operation

```sh
sudo systemctl status entrylens     # state
sudo systemctl restart entrylens    # e.g. after changing the configuration
journalctl -u entrylens             # logs
```

- **Upgrade**: copy the new package into `/tmp` on the server and run
  `sudo apt install /tmp/entrylens_<version>_amd64.deb`; the service restarts and migrates the
  database. The package also replaces the Android app and the firmware for download:
  the app then offers its own update, and each sensor's when the phone taps it. The Configuration
  page highlights the sensors that still have another firmware.
- **Back up** while running, into a file only root can read, as it holds the password hashes too. Do
  not copy the database file while the server runs.

  ```sh
  sudo sh -c 'umask 077; sqlite3 /var/lib/entrylens/entrylens.db ".backup <file>"'
  ```
- **Restore**, then repeat the later changes of users and passwords. The logins in the backup are
  deleted, as some may have been ended since, e.g. a lost phone's.

  ```sh
  sudo systemctl stop entrylens
  sudo rm -f /var/lib/entrylens/entrylens.db-wal /var/lib/entrylens/entrylens.db-shm
  sudo install -o entrylens -g entrylens -m 640 <backup> /var/lib/entrylens/entrylens.db
  sudo -u entrylens sqlite3 /var/lib/entrylens/entrylens.db \
      "DELETE FROM sessions; DELETE FROM login_codes;"
  sudo systemctl start entrylens
  ```
- **Failed logins** are throttled by the server and logged as warnings with the client's address,
  e.g. `login as "admin" from 203.0.113.9 failed`. fail2ban, if installed, bans such
  addresses in the firewall ([deploy/INSTALL.md](../deploy/INSTALL.md) Section 2.6).

Removing the package keeps the database.

### Files

From the package:

| Path                                        | Contents                                              |
|---------------------------------------------|-------------------------------------------------------|
| `/usr/bin/entrylens`                        | The server, with the web interface built in           |
| `/etc/entrylens.toml`                       | Settings, with the ChirpStack token and any SMTP password |
| `/var/lib/entrylens/`                       | The database `entrylens.db`, with its `-wal` and `-shm` files while the server runs; created by the service |
| `/usr/share/entrylens/app/`, `/usr/share/entrylens/firmware/` | The Android app and the sensors' firmware, which Caddy serves for download, without a login |
| `/usr/lib/systemd/system/entrylens.service` | The systemd service                                   |
| `/usr/lib/sysusers.d/entrylens.conf`        | The system user `entrylens`                           |
| `/etc/fail2ban/filter.d/entrylens.conf`, `/etc/fail2ban/jail.d/entrylens.conf` | The bans after failed logins |
| `/usr/share/doc/entrylens/copyright`        | The license                                           |

Set up during the installation ([deploy/INSTALL.md](../deploy/INSTALL.md) Section 2):

| Path                                        | Contents                                              |
|---------------------------------------------|-------------------------------------------------------|
| `/etc/caddy/Caddyfile`                      | The HTTPS site                                        |
| `/etc/postfix/main.cf`, `/etc/postfix/sasl_passwd` | The e-mail relay, and its password             |
| `/etc/fail2ban/jail.d/entrylens.local`     | The address exempt from the bans                      |
| `/etc/ssh/sshd_config.d/10-entrylens.conf`  | SSH login only with a key, not as `root`              |
| `/etc/apt/apt.conf.d/52entrylens`           | The automatic restart after updates                   |

The logs are in the systemd journal.


## Development

Development uses the tools packaged in Ubuntu 26.04:

```sh
sudo apt install build-essential git sqlite3 rustc cargo rustfmt rust-clippy nodejs npm caddy
sudo systemctl disable --now caddy    # `make dev` runs its own
```

To run from the source tree, without installing:

```sh
make demo    # create backend/entrylens.db with demo data (the backend must be stopped)
make dev     # run the backend behind Caddy, and the frontend development server
```

Every page needs a login: `make demo` adds the users `admin` (an administrator) and `viewer`, with
their names as passwords (`backend/dev-users.sql`; `sqlite3 backend/entrylens.db <
backend/dev-users.sql` adds them to another development database). They are only for development:
the server refuses to start with them when `secure_cookies` is on, as it is outside development.

The server is then at `http://<this machine>:8080/`, also from the LAN, for the browser, the phone
and ChirpStack. As in operation, Caddy serves it (`dev.Caddyfile`): the downloads from the folder
`../deploy/releases/`, with `app/` and `firmware/` (another one with `make dev RELEASES=<folder>`),
and everything else from the backend, with the built frontend. For work on the frontend, port 5173
shows its changes immediately. Ctrl+C stops all three.

The development configuration is `backend/dev.toml`; its `title` sets the site's name,
"Development". It turns `secure_cookies` off, as `make dev` serves
plain HTTP; ChirpStack sends the token it sets. The backend logs at the debug level, every request
and the raw ChirpStack events; `RUST_LOG=info make dev` is quieter.
`backend/.cargo/config.toml` sets the time zone to `Europe/Prague` for the backend run from the
source (`make dev`, `make run`) and its tests, unless `TZ` is set.

Under WSL2 in its default NAT mode, the LAN (e.g. ChirpStack) reaches the server only through a
port forwarding from Windows and a firewall rule; in an administrator PowerShell:

```powershell
$wsl = (wsl hostname -I).Trim().Split()[0]
netsh interface portproxy add v4tov4 listenaddress=0.0.0.0 listenport=8080 `
    connectaddress=$wsl connectport=8080
New-NetFirewallRule -DisplayName "Entrylens 8080" -Direction Inbound -Protocol TCP -LocalPort 8080 `
    -RemoteAddress LocalSubnet -Action Allow -Profile Any
```

WSL's address may change when WSL restarts; then run the first two lines again.

| Target          | Does                                                                    |
|-----------------|-------------------------------------------------------------------------|
| `make dev`      | runs the debug build behind Caddy, and the frontend development server  |
| `make run`      | runs only the debug build, with the built frontend, at port 8000        |
| `make demo`     | only creates the database `backend/entrylens.db` anew, with demo data   |
| `make test`     | runs the tests of the frontend and the backend                          |
| `make coverage` | measures the backend's test coverage, see below                         |
| `make lint`     | runs rustfmt, clippy, tsc, ESLint and Prettier                          |
| `make format`   | reformats the backend and the frontend                                  |
| `make api`      | regenerates `openapi.json` and the frontend's types after a change of the API or the version |
| `make debug`    | builds the frontend and the debug binary, without starting it           |
| `make release`  | builds the release binary, with the frontend in it                      |
| `make install`  | copies it into `DESTDIR`, for the package ([deploy](../deploy/README.md)) |
| `make clean`    | removes the build output; keeps the databases and the frontend's dependencies |

`make help` lists the targets. Every target first builds the frontend if it needs it and a source
changed. `backend/` and `frontend/` have Makefiles of their own, for work on only one of them. A
backend test fails if `openapi.json` is out of date; the API is described there, and served at
`/api/openapi.json`. The frontend tests also run in `Europe/Prague` (set in
`frontend/package.json`). The frontend's pages are tested manually against the demo data.

`make coverage` prints the coverage per file and writes a report to
`backend/target/coverage/html/index.html`. It needs the LLVM tools of `rustc`'s LLVM version
(`rustc -vV`), e.g. `sudo apt install llvm-21`.

### Demo data

`make demo` creates three rooms, five doorways and 400 days of passages, with sensors in every state
the web interface shows. It uses the scripts in `demo/`, whose comments describe the details; they
are not in the package.

The data ends when `passages.sql` runs, so the sensors show as silent after `no_report_hours`. To
refresh it, run `make demo` again, or `purge.sql` and then `passages.sql`, which keeps the rooms,
the doorways and the users. `purge.sql` deletes the passages, the occupancy and daily values, the
sensors' reported status and sessions, and the alarms; `check.sql` verifies the stored occupancy and
daily values against the passages, and prints today's occupancy and entries per room for comparison
with the web interface.
