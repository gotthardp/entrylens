# Application Server

The system monitors visitor movement in an exhibition area consisting of one or more rooms
connected by doorways. Each doorway has an inside and an outside: its sensor is mounted on one edge
of the doorframe, so the sensor's body is in the inside room, and the room on the other side is the
outside room. The target installation has 22 rooms and 44 doorways.

Each doorway is equipped with a people-counting sensor that sends reports over LoRaWAN to a
ChirpStack server. The application server, on a public server, receives the sensor reports,
stores the passages through each doorway, and provides a web interface for monitoring and
configuration. Every page of the web interface shows its licence and a link to the project's
source code, to a logged-in user also the server's version, and to an administrator a link to the
page of the Android app that assigns the sensors to the doorways and updates their firmware.


## Monitoring

Every user logs in with a name and a password; without a login, any address of the web interface
shows the login page. Every user can view the Monitoring page. The displayed values are updated as
new sensor reports arrive, without reloading the page; so are those of the Configuration pages,
also when the configuration is edited elsewhere. The Monitoring page is made for a wall screen,
which stays logged in and needs no attention, and also fits phones and tablets.

While a page cannot reach the server, a red warning box says since when its values have not been
updated, so outdated values are never shown as current; it disappears when the connection is back.

### Total occupancy

The Monitoring page displays the estimated total occupancy across all rooms, which is the sum of
the occupancies of the rooms.

Next to the total, the fewest and the most entries into a room since the beginning of the day are
displayed, e.g. "92 - 167": a summary of the list of rooms, not the number of visitors, which
people leaving and coming back make unknown.

An alarm bell is displayed while any doorway's sensor reports a fault or an obstructed view, or has
sent no report within the reporting interval, or any room's occupancy exceeds its threshold.
Hovering over it shows how many, e.g. "2 failed sensors, 1 crowded room"; the list of rooms shows
where.

### Room occupancy

The Monitoring page displays a list of rooms with the estimated current occupancy of each room,
the number of people who have entered each room since the beginning of the current day, and the
number of doorways into or out of the room whose sensors report a fault or an obstructed view, or
have sent no report within the reporting interval. The list shows the fullest rooms first, and can
be sorted by any column.

The occupancy of each room is calculated as the difference between the cumulative number of entries
and exits since the beginning of the current day. This calculation assumes that the exhibition area
is empty at the start of each day.

The current day begins at midnight in the server's local time zone.

If counting errors make the calculated occupancy of a room negative, it is displayed as calculated,
so that they are visible.

The occupancy of rooms that exceed their threshold is marked with a warning sign.

### Occupancy history

The Monitoring page displays a graph of the occupancy of each room and of the total over time, and
of the entries into each room per day. The graph covers a chosen range of days. Ranges longer than
one month show one value per day: the day's highest occupancy and the day's entries.

To keep the graph readable, each room shows either its occupancy or its entries, not both.

### Alarms

The server raises two alarms, and sends an e-mail notification to the alarm recipients when either
of them is raised:

- The **occupancy alarm** is raised when the occupancy of any room first exceeds its threshold;
  the Monitoring page warns about the crowded rooms. It is cleared when the occupancy of all rooms
  has remained at or below their respective thresholds continuously for a configurable period
  (e.g. one hour).
- The **fault alarm** is raised when any sensor first reports a fault or sends no report within
  the reporting interval (Sensor status); the Monitoring page warns about these sensors. It is
  cleared when every sensor has reported without a fault continuously for a configurable period.
  Faults are those of the hardware: an obstructed view is displayed, but neither raises the alarm
  nor keeps it from clearing.

The server checks the alarms by itself, also when no page is open, and remembers them over a
restart, so a restart neither repeats an e-mail nor misses one.


## Configuration

A user is either a viewer or an administrator. Only administrators can open the Configuration
pages and change the rooms and doorways; a viewer sees neither the button to them nor the links
from the warnings. The server settings and the users are managed on the server itself, by whoever
administers it. The sensors' LoRaWAN keys are managed in ChirpStack, not by the application server.

### Rooms and doorways

The Configuration page enables an administrator to define rooms and doorways. Each doorway
connects either two rooms or one room and an outside corridor.

Each room has the following properties:

- Name
- Occupancy threshold

Each doorway has the following properties:

- Inside room, the one the sensor is mounted in
- Outside room (empty if the doorway leads to an outside corridor)
- Sensor DevEUI, which the Android app reads from the sensor's NFC tag and assigns
- Note (optional), which tells apart doorways connecting the same rooms, e.g. "north door"

Several doorways may connect the same pair of rooms, or the same room and the outside corridor;
they then need different notes, whichever room is inside (case is ignored), so the staff can tell
them apart.

The rooms and doorways are defined before the counting starts. A doorway through which passages
have been counted keeps its rooms and cannot be deleted, so that the counted data stays
consistent; its sensor can still be replaced or removed, and new doorways can be added. A room
that a doorway uses cannot be deleted.

For checking the sensors and the counting, the page of a doorway also shows the sensor's network
address (DevAddr), its totals of people in and out and its frame counter, as of its last report, and
lists the passages it reported (people in and out since the previous report, for each report with
passages) with the number of blind zones (firmware DESIGN.md Section 4.4), at worst since the
previous report ("63+" for 63 or all 64). A report without passages is listed if it has blind zones,
as a blind sensor counts nobody. The page of a room lists its occupancy values (after each interval in which
people entered or left it). Both lists show the newest first and load older ones while scrolling.

### Sensor status

The Configuration page displays the list of doorways, including their configuration and the
following sensor status information (like the list of rooms, it can be sorted by any column):

- Last reported fault code, and whether the view is obstructed
- Last reported input voltage
- Firmware version, from the version report after each join
- Time of the last detected passage
- Time of the last received sensor report

The status belongs to the doorway's current sensor: when another sensor is assigned, its fault
code, view, input voltage, firmware version and last report are cleared until the new sensor
reports.
The time of the last passage stays, as the passages belong to the doorway.

The Configuration page highlights doorways whose sensors meet any of the following conditions:

- The sensor reports a fault or an obstructed view
- No passage has been detected for a configurable period
- No sensor report has been received within a configurable reporting interval
- The reported input voltage is below the lowest acceptable voltage
- The reported firmware version is not the released one, which the server has for download: the
  sensor still has to be updated with the Android app

A doorway without a sensor, or whose sensor has not reported yet, counts as silent, in the
highlights, the Monitoring warnings and the fault alarm alike: the occupancy of its rooms is
incomplete without it.

### Android app

The "Android app" link in the footer opens a page for administrators, `/admin/app`, with everything
needed to set up a phone, as three steps:

1. **Install the app**: the download link, with its full address to type in the phone's browser when
   the page is open on a computer. The download needs no login. "Allow the browser to install apps
   when the phone asks."
2. **Connect the app**: "Open the app, tap 'Scan the code' and scan this code". The "Show the
   code" button shows the QR code ("App login code"), which is replaced by a new one every minute,
   with a countdown to it, and at once when a phone has used it. When no new code can be made, e.g.
   without a connection to the server, the code is covered until one can. The code is not made when
   the page opens, so a page only left open shows none; in a background tab, the replacing every
   minute pauses until the tab is shown again.
3. **Use the app**: "Hold the phone to a sensor to assign it to its doorway or update its firmware."

A phone that has the app but whose login has ended needs only step 2. The phone cannot scan its own
screen, so the code is shown on another device; without one, the staff type the name and password,
once the phone knows the server.

### Server settings

The server's administrator manages the users with the `entrylens user` command (names, passwords
of at least 12 characters, roles), and sets up the server in its settings file, not in the web
interface:

- Name of the site: shown in the web interface as "Entrylens / Name", in the browser's title bar and
  in the title of the Monitoring and login pages, and in the Android app
- How long a login lasts: unused, and in all
- Token that ChirpStack sends with the sensor reports
- E-mail server and the alarm recipients
- How long the occupancy must stay at or below the thresholds, and how long the sensors must
  report no fault, before the respective alarm is cleared
- When a sensor counts as silent: how long without a passage, and how long without a report
- Lowest acceptable input voltage of the sensors


## Architecture

The reports from the Entrylens sensors are received by the [ChirpStack](https://www.chirpstack.io/)
server, which posts them to the application server with its HTTP integration, one request per
event. The application server stores the passages in its database, and serves the web interface
and the API.

A sensor report contains the number of people who have passed through the doorway in each direction
(inward and outward) since the sensor started counting, the sensor's fault code (0 when there is no
fault), whether its view is obstructed, how many of its 64 zones were blind at worst since the
previous report, and its input voltage. When anything but the last two changed, a sensor reports 30
seconds after the first change, but at least 5 minutes after its previous report; otherwise every
60 minutes. A sensor
counts from zero again after a reboot and after each rejoin, i.e. with each new LoRaWAN session;
there is no dedicated reboot indicator. From consecutive reports, the server works out the passages
in each direction since the previous report and stores them indefinitely.

### Sensor reports

- ChirpStack's HTTP integration posts each event as JSON to `/api/v1/chirpstack?event=<type>`,
  with the header `Authorization: Bearer <token>` (`[chirpstack] token` in the settings file).
  ChirpStack does not retry a failed request.
- Only `up` events are used. `join` events are only logged, with the doorway and the new DevAddr:
  frequent joins point to power trouble, watchdog resets or a weak radio link; the new session
  shows in the next uplink anyway. Other event types are ignored. An uplink from a DevEUI that no
  doorway has, or on another FPort, is dropped.
- Every event is logged at the info level, with what was done with it; a refused one (wrong
  token, or not a JSON event, e.g. ChirpStack set to Protobuf) at the warning level; its raw body
  at the debug level.
- Payload (firmware DESIGN.md Section 4.3), decoded by this server: FPort 1, 12 bytes, big-endian:
  inward (u32), outward (u32), fault code (u8, a bit mask), view code (u8: bit 7 = view obstructed,
  bits 0-5 = number of blind zones), input voltage (u16, mV; 0 = not measured, stored as `NULL`).
  Each report is logged with these values. FPort 2: the firmware version, printable ASCII of at
  most 32 bytes, stored in the doorway's `firmware`; anything else is logged and ignored.
- Each doorway keeps the session of its last report: DevAddr, frame counter and the two counters.
  A report from the same DevAddr with a higher frame counter and no lower counter gives the
  passages as the differences to the stored counters. An equal frame counter is a duplicate and
  ignored. Anything else (a new DevAddr, a lower frame counter or a lower counter) is a new
  session: the passages are the reported counters. Without a stored session (first report, or
  the DevEUI changed) the report sets only the baseline.
- The frame counter cannot mark the new session on its own: the version uplink comes first, so
  the first counter report of a session has frame counter 1; and after a server outage the new
  session's frame counter may already exceed the stored one. ChirpStack gives the device a new
  DevAddr at each join.
- The passages of a report are timed by its arrival (`interval_end` = the server's time), but at
  least a second after the latest stored passage, so passages never arrive out of order and no
  two share a time.
- A report's number of blind zones is stored in its `passages` row. A report without passages gets a
  row, with 0 in and out, only if this number is not 0. Such a row gives no `occupancy` or `daily`
  rows, does not fix the doorway's rooms, and is deleted with the doorway.
- Every report that is not a duplicate updates the doorway's `fault`, `view_code`, `voltage_mv`,
  `last_report` and session, in one transaction with its passages and their derived rows. Another
  DevEUI clears them and `firmware` (`fault` and `view_code` to 0, the others to `NULL`).
- While the server is down, reports are lost; the next report of the same session carries their
  passages, those of a session that ended unseen are lost.

### Alarms

- Checked by a task of the server after each change (`/events`' "changed") and once a minute, so a
  silent sensor raises the fault alarm with no page open and no report arriving.
- Conditions: the occupancy alarm's, any crowded room; the fault alarm's, any failed sensor, an
  obstructed view left out (Database). Each clears after its condition has been clear for
  `occupancy_clear_minutes` or `fault_clear_minutes`; the condition again restarts the period.
- The state of each alarm is kept in the `alarms` table: when it was raised, since when its
  condition has been clear, and its e-mail until sent. After a restart the server continues from
  it, so no e-mail is repeated or missed.
- E-mail over SMTP (`[alarm]` settings; STARTTLS, TLS or, to a local relay, plain; rustls with the
  system's certificates) to the recipients, when an alarm is raised; none when it clears. It names
  the crowded rooms, or the doorways ("B -> A (note)", with an arrow character) with a fault, no
  report or no sensor, and links to the Monitoring page (`link`). A recipient that the mail server
  refuses is logged as a warning, and the others get the e-mail. One that fails is tried again at
  each check; one still unsent when its alarm clears is dropped, as out of date. Without recipients,
  the alarms are only logged.

### Access control

Built to withstand scanning and password guessing on the public internet. HTTPS is terminated by a
reverse proxy (Caddy) on the same host; the server speaks plain HTTP on `127.0.0.1:8080`.

- **Users**: the `users` table; roles `viewer` and `admin`; managed only with `entrylens user
  add|passwd|remove|list` (no registration, no user management on the web). Passwords: 12-256
  characters, Argon2id with the crate's default parameters (19 MiB, 2 passes), hashed off the
  async runtime.
- **Login**: `POST /login`. A wrong password and an unknown name get the same answer after the same
  work (a dummy hash), so neither tells which names exist.
- **App login code**: the "Android app" page shows a QR code with the site's name, the server's
  address and a one-time code (format: `android/DESIGN.md` Section 3.1.1), which logs the app in as
  the administrator who opened the page, without a name or password.
  - `POST /app-code`, for administrators, makes a random 256-bit code, valid for 2 minutes; the
    database keeps only its SHA-256. The page gets a new code after half of that time, and when
    `/events` tells that a code was used. The earlier codes stay valid until they expire, so neither
    the refresh nor a second open page refuses a code just being scanned.
  - `POST /login/code`, public, deletes the code and starts a session of its own for the app, in one
    transaction, so a code works only once. An unknown, expired or used code gets the same `401`.
    Refused codes are logged as warnings with the address, but not throttled: 256 bits cannot be
    guessed.
  - Setting the user's password or removing the user deletes the codes, like the sessions.
  - Accepted: whoever scans the code first, within the 2 minutes, is logged in as that
    administrator; the staff's own scan is then refused, and `entrylens user passwd` ends the other
    session. A page left showing the code keeps offering a valid one.
- **Sessions**: a random 256-bit token in the cookie `__Host-entrylens` (HttpOnly, Secure,
  SameSite=Strict, Max-Age of the longest session); the database keeps only its SHA-256. A session
  ends at logout, after `session_idle_days` unused (`last_used` written at most once a minute) or
  `session_max_days` in all, and when the user's password is set or the user removed. Ended
  sessions, and expired app login codes, are deleted at the next login.
- **Open pages**, e.g. a wall screen, keep their login: a page checks its session hourly, and a
  check while the session has a live update stream open (`/events`) restarts both periods and
  sends the cookie again with a new Max-Age. A page reconnects its stream by itself, also after an
  error response (e.g. from the proxy while the server restarts) and when no `ping` arrived for 40
  s (a silent network drop); after a reconnection it reloads its data, and itself when the
  server's version changed (an upgrade). It reloads its data at midnight, when the day's values
  start anew.
- **Authorization**, deny by default: every route needs an administrator unless it is among the
  viewers' (`/session`, `/logout`, `/occupancy`, `/timeline`, `/events`) or the public ones
  (`/login`, `/login/code`, `/chirpstack` with its token, `/livez`, `/readyz`, the frontend's
  files).
  `/api/openapi.json` is for administrators. A test checks every path of the OpenAPI document
  without a session, as a viewer and as an administrator. The frontend hides what a viewer cannot
  use; the server's checks are what protect the data.
- **Throttling** of failed logins, in memory, per client address and per lower-case name: after 5
  failures, each locks out for twice as long as the previous one, 15 s up to 15 min (`429` with
  `Retry-After`); a success clears its keys, so do 15 minutes without failure. Accepted: guessing a
  name's password from many addresses also locks out its owner, for at most 15 minutes. Failed and
  refused logins are logged as warnings with the address, for fail2ban. The passwords are checked
  one at a time, as a check takes 19 MB, and an attempt counts even if the client disconnects. A
  name that no user can have (over 50 characters) is refused without being remembered or logged.
- **Client address**: the connection's; from `trusted_proxy` (default `127.0.0.1`), the last
  address of its `X-Forwarded-For`, the one the proxy added.
- **Requests from other sites**: refused (`403`) for every method but `GET` and `HEAD` unless
  `Origin` names the request's host; behind SameSite=Strict, a second line. Not for ChirpStack,
  which posts from a server. The Android app sends `Origin` with the server's address, as browsers
  do.
- **ChirpStack**: a token of at least 32 characters, compared in constant time; optionally only
  from the addresses in `[chirpstack] allow`.
- **Response headers**: a Content-Security-Policy (only this site's scripts, styles, images and
  connections, with Ant Design's inline styles; never framed), `nosniff`, `no-referrer`, and with
  `secure_cookies` HSTS.
- **Limits**: request bodies 64 KiB; 30 s until a response starts (event streams go on); 16 event
  streams per session.
- The server's version is not filled into `index.html`, which every visitor gets, but sent with
  `/session`.
- Not built (added when needed): two-factor login, password reset, user management on the web, an
  audit log.

### Technology

- **Backend**: Rust (edition 2024), Tokio, axum, `sqlx` with SQLite. The built frontend is
  embedded in the binary (`rust-embed`).
- **Frontend**: React with TypeScript, built with Vite; Ant Design, Chart.js (with the zoom
  plugin and the Day.js adapter), Day.js, TanStack Query, React Router. English only.
- **Settings**: TOML file `/etc/entrylens.toml` (path overridable with `ENTRYLENS_CONFIG`), not the
  database; unknown keys are rejected at start-up. The site's name is filled into `index.html` as
  the server serves it, so there is no settings endpoint; the server's version comes with
  `/session` (Access control). The released firmware version is read at start-up from
  `firmware/index.json` in the downloads (Build and deployment); without it, no firmware counts as
  outdated.
- **Logging**: `tracing` to stdout, collected by journald; level set by `RUST_LOG`. Requests are
  logged at the debug level (`tower-http`), server errors at the error level.

### Database

SQLite, a single file in WAL mode. Times are Unix time in seconds; local days are computed in SQL
(`localtime` / `utc` modifiers), in the server's time zone. Migrations are embedded in the server,
run on start-up and never changed once released.

```sql
CREATE TABLE rooms (
    id        INTEGER PRIMARY KEY,
    name      TEXT    NOT NULL UNIQUE COLLATE NOCASE,  -- trimmed, 1-100 characters
    threshold INTEGER NULL CHECK (threshold > 0)       -- crowded above it; NULL = none
) STRICT;

CREATE TABLE doorways (
    id           INTEGER PRIMARY KEY,
    dev_eui      TEXT    NULL UNIQUE,  -- the sensor's, 16 upper-case hex digits; NULL = none
    inside_room  INTEGER NOT NULL REFERENCES rooms(id),
    outside_room INTEGER NULL     REFERENCES rooms(id),  -- NULL = outside corridor
    note         TEXT    NULL,  -- e.g. "north door": trimmed, 1-50 characters; NULL = none
    fault        INTEGER NOT NULL DEFAULT 0,  -- last fault code from the sensor; 0 = none
    view_code    INTEGER NOT NULL DEFAULT 0,  -- bit 7 = view obstructed, bits 0-5 = blind zones
    voltage_mv   INTEGER NULL,  -- last reported input voltage, mV; NULL before the first report
    last_report  INTEGER NULL,  -- Unix time of the last report; NULL before the first report
    firmware     TEXT    NULL,  -- version from the version uplink; NULL before it
    -- Session of the last report; all NULL before the first report or after a DevEUI change.
    dev_addr       TEXT    NULL,  -- 8 upper-case hex digits
    f_cnt          INTEGER NULL,  -- frame counter
    inbound_total  INTEGER NULL,  -- the sensor's cumulative counters, inward and outward
    outbound_total INTEGER NULL,
    CHECK (outside_room IS NULL OR outside_room <> inside_room)
) STRICT;

-- Doorways connecting the same rooms, in either direction, differ in their note (case ignored);
-- 0 stands for the outside corridor.
CREATE UNIQUE INDEX doorways_rooms_note ON doorways (
    min(inside_room, IFNULL(outside_room, 0)), max(inside_room, IFNULL(outside_room, 0)),
    IFNULL(note, '') COLLATE NOCASE
);

CREATE TABLE passages (
    id           INTEGER PRIMARY KEY,
    doorway      INTEGER NOT NULL REFERENCES doorways(id),
    interval_end INTEGER NOT NULL,  -- Unix time; when the report arrived
    inbound      INTEGER NOT NULL CHECK (inbound  >= 0),
    outbound     INTEGER NOT NULL CHECK (outbound >= 0),
    -- 63 also stands for all 64. A row without passages only if not 0.
    blind_zones  INTEGER NOT NULL DEFAULT 0 CHECK (blind_zones BETWEEN 0 AND 63),
    UNIQUE (doorway, interval_end)  -- no duplicate intervals
) STRICT;
CREATE INDEX passages_by_time ON passages (interval_end);

-- Derived from the passages, written together with them.
CREATE TABLE occupancy (
    id        INTEGER PRIMARY KEY,
    room      INTEGER NOT NULL REFERENCES rooms(id) ON DELETE CASCADE,
    timestamp INTEGER NOT NULL,  -- an interval_end of the passages
    count     INTEGER NOT NULL,  -- people in the room after the interval, since local midnight
    UNIQUE (room, timestamp)
) STRICT;

-- Derived from the passages and the occupancy, written together with them.
CREATE TABLE daily (
    id         INTEGER PRIMARY KEY,
    room       INTEGER NULL REFERENCES rooms(id) ON DELETE CASCADE,  -- NULL = the total
    day        INTEGER NOT NULL,  -- Unix time of the local midnight starting the day
    peak       INTEGER NOT NULL,  -- highest occupancy of the day, at least 0 (that of midnight)
    entries    INTEGER NULL,      -- people who entered the room; NULL for the total
    last_entry INTEGER NULL,      -- end of the day's last passage interval with entries
    CHECK ((room IS NULL) = (entries IS NULL)),
    CHECK (room IS NOT NULL OR last_entry IS NULL)
) STRICT;
CREATE UNIQUE INDEX daily_by_day ON daily (day, IFNULL(room, 0));

CREATE TABLE users (
    id       INTEGER PRIMARY KEY,
    name     TEXT    NOT NULL UNIQUE COLLATE NOCASE,  -- trimmed, 1-50 characters
    password TEXT    NOT NULL,  -- Argon2id hash, PHC string format
    role     TEXT    NOT NULL CHECK (role IN ('viewer', 'admin'))
) STRICT;

CREATE TABLE sessions (
    token     BLOB    PRIMARY KEY,  -- SHA-256 of the cookie's token, which is not stored
    user      INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    created   INTEGER NOT NULL,
    last_used INTEGER NOT NULL   -- updated at most once a minute
) STRICT;
CREATE INDEX sessions_by_user ON sessions (user);

-- One-time codes that log in the Android app, until used or expired.
CREATE TABLE login_codes (
    code    BLOB    PRIMARY KEY,  -- SHA-256 of the code, which is not stored
    user    INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    expires INTEGER NOT NULL
) STRICT;
CREATE INDEX login_codes_by_user ON login_codes (user);

CREATE TABLE alarms (
    kind        TEXT    PRIMARY KEY CHECK (kind IN ('occupancy', 'fault')),  -- both rows exist
    raised      INTEGER NULL,  -- Unix time it was raised; NULL = not raised
    clear_since INTEGER NULL,  -- while raised: since when its condition has been clear
    subject     TEXT    NULL,  -- its e-mail, until sent
    body        TEXT    NULL
) STRICT;
```

- **`occupancy` table**: one row per room and passage interval in which people entered or left
  the room, written together with the passages (by the demo scripts or the sensor reports). Never
  rebuilt or recalculated (no rebuild code, no triggers): passages never arrive out of order, so
  rows are only appended.
- **`daily` table**: one row per room and local day with passages, and one for the total, for the
  daily entries of the timelines and the timelines longer than a month, which would otherwise read
  every passage of the range. Written together with the `occupancy` rows of the day.
- **No total entries**: visitors can leave and come back, so how many came on a day is not known;
  it is estimated by the entries into the room they usually enter first.
- **Fixed doorways**: the rooms of a doorway with passages cannot be changed, so the stored
  passages, occupancy and daily values always match the doorways' rooms.
- **Deletions** of a room used by a doorway, or of a doorway with passages, are refused by the
  foreign keys.
- **Room occupancy** since local midnight = `SUM inbound(inside = room) + SUM outbound(outside =
  room) - SUM outbound(inside = room) - SUM inbound(outside = room)`. Negative values are kept.
- **Current occupancy** of a room = the `count` of its latest `occupancy` row since local
  midnight, or 0.
- **Total occupancy** = the sum of the room occupancies.
- **Entries into a room** since local midnight = `SUM inbound(inside = room) + SUM outbound(outside
  = room)`, from `passages` joined with the doorways.
- **Crowded room**: current occupancy > threshold.
- **Sensor status** of a doorway, checked at each request against the `[monitoring]` settings: no
  passage (the last interval with a passage, or none) for `no_passage_hours`, no report for
  `no_report_hours` (both also when there was none yet, e.g. without a sensor), voltage below
  `min_voltage`.
- **Failed sensor**, for the Monitoring warnings: `fault <> 0`, no report for `no_report_hours`, or
  the view obstructed (bit 7 of `view_code`). The fault alarm leaves the view out.

### API

REST under `/api/v1`, JSON in and out. The OpenAPI document is generated from the code with
`utoipa` and served at `/api/openapi.json`; the frontend's API client is typed from it
(`openapi-typescript`, `openapi-fetch`). Access as in "Access control": a session cookie, except
for the logins and the ChirpStack endpoint, which needs its token instead.

`POST` returns `201` with the created object, `PUT` `200` with the updated object, `DELETE` `204`.
Errors: status code with `{ "error": "<message>" }` - `400` invalid input, `401` no session, a
failed login or a ChirpStack event without the token, `403` not for viewers, a request from another
site or a ChirpStack event from an address not allowed, `404` unknown id, `409` a duplicate room
name or DevEUI, a delete blocked by references, or other rooms for a doorway with passages, `429`
too many failed logins or event streams.

| Method & path                          | Purpose                                                |
|----------------------------------------|--------------------------------------------------------|
| `POST   /login`                        | `{ name, password }`: starts a session, in the cookie; `{ name, role, version }` |
| `POST   /login/code`                   | `{ code }`: as `/login`, with an app login code (Access control) |
| `POST   /app-code`                     | Makes an app login code for the logged-in administrator: `{ code, valid_seconds }` |
| `POST   /logout`                       | Ends the session, removes the cookie; `204`            |
| `GET    /session`                      | `{ name, role, version }` - the logged-in user, and the server's version; renews a session with an open page (Access control) |
| `GET    /rooms`                        | List rooms                                             |
| `POST   /rooms`                        | Create room                                            |
| `PUT    /rooms/{id}`                   | Update room (name and threshold)                       |
| `DELETE /rooms/{id}`                   | Delete room (409 if used by a doorway)                 |
| `GET    /rooms/{id}/occupancy?before=<unix>` | `[{ timestamp, count }]` - a page of the room's `occupancy` rows: the latest 100 before `before` (optional), newest first |
| `GET    /doorways`                     | List doorways, with the sensor status: last passage, `no_passage`, `no_report`, `low_voltage`, firmware, `outdated_firmware`; and the session of the last report |
| `POST   /doorways`                     | Create doorway                                         |
| `PUT    /doorways/{id}`                | Update doorway: DevEUI, note, and rooms only while it has no passages (else 409) |
| `DELETE /doorways/{id}`                | Delete doorway (409 if it has passages)                |
| `GET    /doorways/{id}/passages?before=<unix>` | `[{ interval_end, inbound, outbound, blind_zones }]` - a page of the doorway's passages, and of its reports with only blind zones, like the occupancy |
| `GET    /occupancy`                    | `{ total, failed_sensors, crowded_rooms, rooms: [{ id, name, occupancy, entries, failed_sensors, crowded }] }` - current occupancy and entries today; doorways with a failed sensor, in all and per room; crowded rooms |
| `GET    /timeline?start=<unix>&end=<unix>` | `{ bucket, total: [[time, count]], rooms: [{ id, name, occupancy: [[time, count]], entries: [[time, count]] }] }` - see below; at most 3660 days and an hour (DST), otherwise `400` |
| `GET    /events`                       | Server-Sent Events: a message "changed" whenever a sensor report or a firmware version is stored (not a duplicate) or the configuration is edited; the frontend then reloads the shown page's data, and also after a reconnection. An event `code-used` when an app login code was used. A `ping` event every 15 s. The streams end at shutdown, which would otherwise wait for them |
| `POST   /chirpstack?event=<type>`      | ChirpStack HTTP integration: an event, JSON; `204`, also for an ignored event (see "Sensor reports") |

Timeline, for all rooms at once:

- **occupancy** of each room and the **total**, restarting at 0 at each local midnight:
  - up to 25 hours (300 passage intervals), `bucket` 0: a point after each passage interval, and
    a 0 at each local midnight up to now;
  - up to 31 days and an hour: at most 300 buckets of the shortest of 10, 15, 30 minutes, 1, 2, 3
    hours that fits, stepped from each local midnight (on the day of a DST change, 2- and 3-hour
    buckets after the change start an hour off); a point at the start of each bucket with the
    highest count within it (so no peak is lost); `null` for buckets after now;
  - longer than 31 days and an hour, `bucket` 86400: a point at each local midnight with the
    day's highest count, from the `daily` table; `null` for days after today.
- **entries** per local day, from the `daily` table: one point per day with entries, at the day's
  last passage interval with entries, with the day's total; including the days before and after
  the interval, so the line reaches its edges.

Outside `/api/v1`: `GET /livez` (process running), `GET /readyz` (database migrated). Other
paths under `/api/` return a JSON `404`; all other paths serve the frontend to `GET` and `HEAD`,
and return `405` to other methods.

### Build and deployment

- One program serving the API and the frontend, one process, one port, one SQLite file; plain HTTP
  on `127.0.0.1`, behind a reverse proxy on the same host that terminates HTTPS (Caddy, with its
  automatic Let's Encrypt certificates); no Docker.
- The proxy also serves the downloads under `/app/` and `/firmware/`, from `/usr/share/entrylens/`
  (the Caddyfile in `../docs/installation.md`): the Android app and the signed firmware images, with
  the indexes `app/index.json` and `firmware/index.json` that the app reads (`android/DESIGN.md`
  Sections 2 and 4.1). They need no login: the images are signed and the app is open source. The
  "Android app" page links to the latest app, `app/entrylens.apk`.
- The package contains these downloads, so one installation updates the server, the app and the
  firmware together, in versions tested together. So each release of the app or the firmware needs a
  new package.
- The museum's network lets the LoRaWAN gateway connect out to the server over HTTPS, for
  ChirpStack's HTTP integration (on the gateway, or on a separate ChirpStack server).
- Installed on a public Linux server, separate from ChirpStack, running Debian 13 or newer, as a
  `.deb` built with `dpkg-deb`. Debian gives free security updates for every package the server
  needs; Ubuntu does not for Caddy and fail2ban.
- The package is built on Ubuntu 26.04, as the Rust and Node.js of Debian 13 are too old. The binary
  needs only glibc 2.34, although Ubuntu's is newer than Debian's 2.41; `dpkg-shlibdeps` writes the
  version into the package, so `apt` refuses one that would not start.
- Besides the Entrylens package, the server uses only standard Debian packages (Caddy, fail2ban,
  Postfix for the alarm e-mails, `sqlite3` for backups), from no other repository.
- The package installs the binary, the downloads, a system user `entrylens`, the data directory
  `/var/lib/entrylens/` (kept when the package is removed), the settings file (a conffile, mode
  `640`, as it holds the ChirpStack token and the SMTP password), a hardened systemd unit, and the
  fail2ban filter and jail for failed logins. An upgrade restarts the service, which applies new
  migrations. fail2ban is only recommended, not required, as the server throttles logins itself.
- Backups with `sqlite3 ... ".backup <file>"`; copying the file directly is unsafe in WAL mode. The
  museum makes them itself; the package brings no backup job.
- The server does not watch itself: the museum's own monitoring (e.g. Zabbix) checks `/livez` and
  `/readyz`.
- Built and developed with the tools packaged in Ubuntu (no `rustup`, `nvm` or `pnpm`). No
  CPU-specific code or dependencies (bundled SQLite, `rustls` instead of OpenSSL), so the server
  can be built for any CPU that Linux runs on.
