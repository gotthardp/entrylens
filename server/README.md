# Entrylens Application Server

The application server stores the passages counted by Entrylens sensors and provides a web interface
with the occupancy of the rooms, entry statistics and the status of the sensors. See
[DESIGN.md](DESIGN.md) for the system. For development without sensors, there is
[demo data](#demo-data). Licensed under the
[Mozilla Public License 2.0](https://mozilla.org/MPL/2.0/).


## Installation and operation

The installation on a server, with the HTTPS proxy, is described step by step in
[installation.md](../docs/installation.md#installing-the-server); users, backups, upgrades, logs,
files and troubleshooting in [user-guide.md](../docs/user-guide.md).

The `.deb` package ([building](../deploy/README.md#release-process)), for Debian 13 or
newer, installs the server as the systemd service `entrylens`, running as the user `entrylens`,
enabled and started on installation. The server listens on `127.0.0.1:8080` only: a reverse proxy on
the same host serves it over HTTPS.


## Configuration

The settings are in `/etc/entrylens.toml` ([TOML](https://toml.io/)), which describes each of them:
[deploy/entrylens.toml](../deploy/entrylens.toml). All keys are optional, unknown keys stop the
server. The installed file has the defaults written out, except for the SMTP server: it is set to a
mail server on the same host, while the default is none.

Environment variables:

- `ENTRYLENS_CONFIG`: another configuration file.
- `ENTRYLENS_DOWNLOADS`: another folder than `/usr/share/entrylens` with the released firmware,
  whose version the sensors should run.
- `RUST_LOG`: the log level, by default `info`, set in the systemd unit.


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
