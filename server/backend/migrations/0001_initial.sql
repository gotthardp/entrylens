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
    -- Tells apart doorways connecting the same rooms, e.g. "north door": trimmed, 1-50
    -- characters; NULL = none.
    note         TEXT    NULL,
    fault        INTEGER NOT NULL DEFAULT 0,  -- last fault code from the sensor; 0 = none
    -- Last view code from the sensor (firmware DESIGN.md Section 4.4): bit 7 = view obstructed,
    -- bit 6 unused, bits 0-5 = number of blind zones.
    view_code    INTEGER NOT NULL DEFAULT 0,
    voltage_mv   INTEGER NULL,  -- last reported input voltage, mV; NULL before the first report
    last_report  INTEGER NULL,  -- Unix time of the last report; NULL before the first report
    -- The firmware version of the sensor, from its version uplink after each join; NULL before
    -- it, and after a DevEUI change.
    firmware     TEXT    NULL,
    -- Session of the last report; all NULL before the first report or after a DevEUI change.
    dev_addr       TEXT    NULL,  -- 8 upper-case hex digits
    f_cnt          INTEGER NULL,  -- frame counter
    inbound_total  INTEGER NULL,  -- the sensor's cumulative counters, inward and outward
    outbound_total INTEGER NULL,
    CHECK (length(dev_eui) = 16 AND dev_eui NOT GLOB '*[^0-9A-F]*'),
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
    interval_end INTEGER NOT NULL,  -- Unix time, seconds; when the report arrived
    inbound      INTEGER NOT NULL CHECK (inbound  >= 0),
    outbound     INTEGER NOT NULL CHECK (outbound >= 0),
    -- The report's number of blind zones; 63 also stands for all 64. A report without passages has
    -- a row, with 0 in and out, only if it has blind zones.
    blind_zones  INTEGER NOT NULL DEFAULT 0 CHECK (blind_zones BETWEEN 0 AND 63),
    UNIQUE (doorway, interval_end)  -- no duplicate intervals
) STRICT;

-- Time ranges of entries.
CREATE INDEX passages_by_time ON passages (interval_end);

-- Derived data, written together with the passages; see DESIGN.md.

-- For each room, one row per passage interval in which people entered or left the room.
CREATE TABLE occupancy (
    id        INTEGER PRIMARY KEY,
    room      INTEGER NOT NULL REFERENCES rooms(id) ON DELETE CASCADE,
    timestamp INTEGER NOT NULL,  -- an interval_end of the passages
    count     INTEGER NOT NULL,  -- people in the room after the interval, since local midnight
    UNIQUE (room, timestamp)
) STRICT;

-- For each room and local day with passages, and for the total (room NULL): the timelines' daily
-- entries and their points per day. The total has no entries: visitors can leave and come back,
-- so how many came on a day is not known (it is estimated by the entries into the room they
-- usually enter first).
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

-- Users of the web interface, managed with `entrylens user`.
CREATE TABLE users (
    id       INTEGER PRIMARY KEY,
    name     TEXT    NOT NULL UNIQUE COLLATE NOCASE,  -- trimmed, 1-50 characters
    password TEXT    NOT NULL,  -- Argon2id hash, PHC string format
    role     TEXT    NOT NULL CHECK (role IN ('viewer', 'admin'))
) STRICT;

-- Login sessions, until logout, or until unused or old for the configured days.
CREATE TABLE sessions (
    token     BLOB    PRIMARY KEY,  -- SHA-256 of the cookie's token, which is not stored
    user      INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    created   INTEGER NOT NULL,  -- Unix time
    last_used INTEGER NOT NULL   -- Unix time, updated at most once a minute
) STRICT;
CREATE INDEX sessions_by_user ON sessions (user);

-- One-time codes that log in the Android app, until used or expired.
CREATE TABLE login_codes (
    code    BLOB    PRIMARY KEY,  -- SHA-256 of the code, which is not stored
    user    INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    expires INTEGER NOT NULL      -- Unix time
) STRICT;
CREATE INDEX login_codes_by_user ON login_codes (user);

-- The two alarms, checked by the server once a minute and after each change.
CREATE TABLE alarms (
    kind        TEXT    PRIMARY KEY CHECK (kind IN ('occupancy', 'fault')),
    raised      INTEGER NULL,  -- Unix time it was raised; NULL = not raised
    clear_since INTEGER NULL,  -- while raised: since when its condition has been clear
    subject     TEXT    NULL,  -- its e-mail, until sent
    body        TEXT    NULL
) STRICT;
INSERT INTO alarms (kind) VALUES ('occupancy'), ('fault');
