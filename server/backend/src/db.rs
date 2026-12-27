// SPDX-License-Identifier: MPL-2.0

//! Database connection and the room and doorway repositories.

use std::path::Path;
use std::str::FromStr;

use serde::{Deserialize, Serialize};
use sqlx::migrate::Migrator;
use sqlx::sqlite::{SqliteConnectOptions, SqliteJournalMode, SqlitePoolOptions, SqliteSynchronous};
use sqlx::{FromRow, SqliteExecutor, SqlitePool};
use utoipa::ToSchema;

static MIGRATOR: Migrator = sqlx::migrate!();

/// Opens (creating if needed) the database file and applies pending migrations.
pub async fn connect(path: &Path) -> Result<SqlitePool, sqlx::Error> {
    let options = SqliteConnectOptions::new()
        .filename(path)
        .create_if_missing(true)
        .journal_mode(SqliteJournalMode::Wal)
        .synchronous(SqliteSynchronous::Normal)
        .foreign_keys(true)
        // Sorting for window functions and ordered aggregates stays in memory.
        .pragma("temp_store", "memory");
    let pool = SqlitePoolOptions::new().connect_with(options).await?;
    MIGRATOR.run(&pool).await?;
    Ok(pool)
}

/// Opens a migrated in-memory database, for tests. One connection, kept open for the lifetime
/// of the pool, since every connection to `:memory:` is a separate database.
pub async fn connect_in_memory() -> Result<SqlitePool, sqlx::Error> {
    let options = SqliteConnectOptions::from_str("sqlite::memory:")?.foreign_keys(true);
    let pool = SqlitePoolOptions::new()
        .max_connections(1)
        .idle_timeout(None)
        .max_lifetime(None)
        .connect_with(options)
        .await?;
    MIGRATOR.run(&pool).await?;
    Ok(pool)
}

/// The local midnight (Unix time) that starts the day of `time`, moved by `days` days.
pub async fn local_midnight(
    db: impl SqliteExecutor<'_>,
    time: i64,
    days: i64,
) -> sqlx::Result<i64> {
    sqlx::query_scalar(
        "SELECT CAST(strftime('%s', ?, 'unixepoch', 'localtime', 'start of day', ?, 'utc')
                     AS INTEGER)",
    )
    .bind(time)
    .bind(format!("{days:+} days"))
    .fetch_one(db)
    .await
}

#[derive(Debug, Serialize, FromRow, ToSchema)]
pub struct Room {
    pub id: i64,
    pub name: String,
    /// Occupancy above which the room is crowded; `null` for none.
    pub threshold: Option<i64>,
}

#[derive(Debug, Deserialize, ToSchema)]
pub struct RoomInput {
    /// Room name; leading and trailing spaces are removed, 1-100 characters, unique
    /// (case-insensitive).
    pub name: String,
    /// Occupancy above which the room is crowded, at least 1; `null` or missing for none.
    pub threshold: Option<i64>,
}

impl RoomInput {
    /// The name without leading and trailing spaces, if it is valid.
    pub fn valid_name(&self) -> Result<&str, &'static str> {
        let name = self.name.trim();
        match name.chars().count() {
            0 => Err("room name must not be empty"),
            1..=100 => Ok(name),
            _ => Err("room name must have at most 100 characters"),
        }
    }

    /// The threshold, if it is valid.
    pub fn valid_threshold(&self) -> Result<Option<i64>, &'static str> {
        match self.threshold {
            Some(t) if t < 1 => Err("occupancy threshold must be at least 1"),
            t => Ok(t),
        }
    }
}

#[derive(Debug, Serialize, FromRow, ToSchema)]
pub struct Doorway {
    pub id: i64,
    /// DevEUI of the sensor, 16 hexadecimal digits in upper case; `null` for none.
    pub dev_eui: Option<String>,
    pub inside_room: i64,
    /// `null` for a doorway to the outside corridor.
    pub outside_room: Option<i64>,
    /// Tells apart doorways connecting the same rooms, e.g. "north door"; `null` for none.
    pub note: Option<String>,
    /// Whether passages were counted through the doorway; it then cannot be deleted, nor can its
    /// rooms be changed.
    pub has_passages: bool,
    /// Fault code the sensor last reported, of its hardware; 0 = no fault.
    pub fault: i64,
    /// View code the sensor last reported: bit 7 = view obstructed, bits 0 to 5 = number of
    /// blind zones.
    pub view_code: i64,
    /// Input voltage the sensor last reported, in millivolts; `null` before its first report.
    pub voltage_mv: Option<i64>,
    /// When the sensor last reported (Unix time); `null` before its first report.
    pub last_report: Option<i64>,
    /// Firmware version the sensor reported after it last joined; `null` before.
    pub firmware: Option<String>,
    /// End of the last passage interval with a passage (Unix time); `null` if there is none.
    pub last_passage: Option<i64>,
    /// The session of the last report, all `null` before the first report or after a change of
    /// the DevEUI: the sensor's network address (8 hexadecimal digits in upper case), its frame
    /// counter, and its cumulative counters of passages into and out of the inside room.
    pub dev_addr: Option<String>,
    pub f_cnt: Option<i64>,
    pub inbound_total: Option<i64>,
    pub outbound_total: Option<i64>,
}

#[derive(Debug, Deserialize, ToSchema)]
pub struct DoorwayInput {
    /// DevEUI of the sensor: 16 hexadecimal digits, optionally separated by spaces, `-` or `:`;
    /// `null`, missing or empty for none.
    #[serde(default)]
    pub dev_eui: Option<String>,
    pub inside_room: i64,
    /// `null` for a doorway to the outside corridor.
    pub outside_room: Option<i64>,
    /// Tells apart doorways connecting the same rooms, e.g. "north door": leading and trailing
    /// spaces are removed, at most 50 characters; `null`, missing or empty for none.
    #[serde(default)]
    pub note: Option<String>,
}

impl DoorwayInput {
    /// The input if it is valid, with the DevEUI as 16 upper-case digits and the note trimmed
    /// (each `None` if empty).
    pub fn normalized(mut self) -> Result<Self, &'static str> {
        if self.outside_room == Some(self.inside_room) {
            return Err("inside and outside room must differ");
        }
        if let Some(note) = &self.note {
            let note = note.trim();
            if note.chars().count() > 50 {
                return Err("the note must have at most 50 characters");
            }
            if note.chars().any(char::is_control) {
                return Err("the note must not contain control characters");
            }
            self.note = (!note.is_empty()).then(|| note.to_owned());
        }
        if let Some(text) = &self.dev_eui {
            let digits: String = text
                .chars()
                .filter(|c| !matches!(c, ' ' | '-' | ':'))
                .map(|c| c.to_ascii_uppercase())
                .collect();
            self.dev_eui = match digits.len() {
                0 => None,
                16 if digits.chars().all(|c| c.is_ascii_hexdigit()) => Some(digits),
                _ => return Err("the DevEUI must have 16 hexadecimal digits"),
            };
        }
        Ok(self)
    }
}

pub async fn list_rooms(pool: &SqlitePool) -> sqlx::Result<Vec<Room>> {
    sqlx::query_as("SELECT id, name, threshold FROM rooms ORDER BY name, id")
        .fetch_all(pool)
        .await
}

pub async fn create_room(
    pool: &SqlitePool,
    name: &str,
    threshold: Option<i64>,
) -> sqlx::Result<Room> {
    sqlx::query_as(
        "INSERT INTO rooms (name, threshold) VALUES (?, ?) RETURNING id, name, threshold",
    )
    .bind(name)
    .bind(threshold)
    .fetch_one(pool)
    .await
}

pub async fn update_room(
    pool: &SqlitePool,
    id: i64,
    name: &str,
    threshold: Option<i64>,
) -> sqlx::Result<Option<Room>> {
    sqlx::query_as(
        "UPDATE rooms SET name = ?, threshold = ? WHERE id = ? RETURNING id, name, threshold",
    )
    .bind(name)
    .bind(threshold)
    .bind(id)
    .fetch_optional(pool)
    .await
}

/// Returns `false` if there is no such room.
pub async fn delete_room(pool: &SqlitePool, id: i64) -> sqlx::Result<bool> {
    let result = sqlx::query("DELETE FROM rooms WHERE id = ?")
        .bind(id)
        .execute(pool)
        .await?;
    Ok(result.rows_affected() > 0)
}

// The last passage through the (doorway, interval_end) index, backwards from the latest.
const DOORWAY_COLUMNS: &str = "d.id, d.dev_eui, d.inside_room, d.outside_room, d.note,
     EXISTS (SELECT 1 FROM passages p
             WHERE p.doorway = d.id AND p.inbound + p.outbound > 0) AS has_passages, d.fault,
     d.view_code, d.voltage_mv, d.last_report, d.firmware,
     (SELECT p.interval_end FROM passages p
      WHERE p.doorway = d.id AND p.inbound + p.outbound > 0
      ORDER BY p.interval_end DESC LIMIT 1) AS last_passage,
     d.dev_addr, d.f_cnt, d.inbound_total, d.outbound_total";

/// The order of the doorways `d` in lists: by the name of the inside room `ri`, then of the outside
/// room `ro` (the outside corridor first), then by note.
pub const DOORWAY_ORDER: &str = "ri.name, ro.name NULLS FIRST, d.note NULLS FIRST, d.id";

/// Doorways in [`DOORWAY_ORDER`].
pub async fn list_doorways(pool: &SqlitePool) -> sqlx::Result<Vec<Doorway>> {
    sqlx::query_as(&format!(
        "SELECT {DOORWAY_COLUMNS}
         FROM doorways d
         JOIN rooms ri ON ri.id = d.inside_room
         LEFT JOIN rooms ro ON ro.id = d.outside_room
         ORDER BY {DOORWAY_ORDER}"
    ))
    .fetch_all(pool)
    .await
}

pub async fn get_doorway(pool: &SqlitePool, id: i64) -> sqlx::Result<Option<Doorway>> {
    sqlx::query_as(&format!(
        "SELECT {DOORWAY_COLUMNS} FROM doorways d WHERE d.id = ?"
    ))
    .bind(id)
    .fetch_optional(pool)
    .await
}

pub async fn create_doorway(pool: &SqlitePool, input: &DoorwayInput) -> sqlx::Result<Doorway> {
    let id: i64 = sqlx::query_scalar(
        "INSERT INTO doorways (dev_eui, inside_room, outside_room, note) VALUES (?, ?, ?, ?)
         RETURNING id",
    )
    .bind(&input.dev_eui)
    .bind(input.inside_room)
    .bind(input.outside_room)
    .bind(&input.note)
    .fetch_one(pool)
    .await?;
    get_doorway(pool, id).await?.ok_or(sqlx::Error::RowNotFound)
}

/// Changes the doorway's rooms, note and sensor. The rooms cannot change once passages were
/// counted through it (the stored passages and occupancy belong to its rooms), but the same rooms
/// are accepted, so its sensor can still be replaced. Another DevEUI clears the session of the
/// last report, so the new sensor's first report sets the baseline, and the sensor status (fault,
/// view, voltage, last report, firmware), which belonged to the old sensor. `None` if there is no
/// such doorway or its rooms cannot change.
pub async fn update_doorway(
    pool: &SqlitePool,
    id: i64,
    input: &DoorwayInput,
) -> sqlx::Result<Option<Doorway>> {
    let updated = sqlx::query(
        "UPDATE doorways SET dev_eui = ?4, inside_room = ?1, outside_room = ?2, note = ?5,
                dev_addr = IIF(dev_eui IS ?4, dev_addr, NULL),
                f_cnt = IIF(dev_eui IS ?4, f_cnt, NULL),
                inbound_total = IIF(dev_eui IS ?4, inbound_total, NULL),
                outbound_total = IIF(dev_eui IS ?4, outbound_total, NULL),
                fault = IIF(dev_eui IS ?4, fault, 0),
                view_code = IIF(dev_eui IS ?4, view_code, 0),
                voltage_mv = IIF(dev_eui IS ?4, voltage_mv, NULL),
                last_report = IIF(dev_eui IS ?4, last_report, NULL),
                firmware = IIF(dev_eui IS ?4, firmware, NULL)
         WHERE id = ?3
           AND (NOT EXISTS (SELECT 1 FROM passages WHERE doorway = ?3 AND inbound + outbound > 0)
                OR (inside_room = ?1 AND outside_room IS ?2))",
    )
    .bind(input.inside_room)
    .bind(input.outside_room)
    .bind(id)
    .bind(&input.dev_eui)
    .bind(&input.note)
    .execute(pool)
    .await?;
    if updated.rows_affected() == 0 {
        return Ok(None);
    }
    get_doorway(pool, id).await
}

/// Returns `false` if there is no such doorway.
///
/// The rows of reports with only blind zones go with it; one with passages makes it fail (by the
/// foreign key), and then nothing is deleted.
pub async fn delete_doorway(pool: &SqlitePool, id: i64) -> sqlx::Result<bool> {
    let mut tx = pool.begin_with("BEGIN IMMEDIATE").await?;
    sqlx::query("DELETE FROM passages WHERE doorway = ? AND inbound + outbound = 0")
        .bind(id)
        .execute(&mut *tx)
        .await?;
    let result = sqlx::query("DELETE FROM doorways WHERE id = ?")
        .bind(id)
        .execute(&mut *tx)
        .await?;
    tx.commit().await?;
    Ok(result.rows_affected() > 0)
}

/// A passage interval of a doorway, as the sensor reported it; without passages only if the sensor
/// had blind zones.
#[derive(Debug, Serialize, FromRow, ToSchema)]
pub struct Passage {
    /// End of the interval (Unix time): when the report arrived.
    pub interval_end: i64,
    /// People who went into the inside room.
    pub inbound: i64,
    /// People who went out of the inside room.
    pub outbound: i64,
    /// The most zones without a reading during the interval; 63 also stands for all 64.
    pub blind_zones: i64,
}

/// The latest `limit` passage intervals of a doorway that end before `before` (all if `None`),
/// newest first, with those that have only blind zones, through the (doorway, interval_end) index;
/// `None` for an unknown doorway.
pub async fn passage_page(
    pool: &SqlitePool,
    doorway: i64,
    before: Option<i64>,
    limit: i64,
) -> sqlx::Result<Option<Vec<Passage>>> {
    if !exists(
        pool,
        "SELECT EXISTS (SELECT 1 FROM doorways WHERE id = ?)",
        doorway,
    )
    .await?
    {
        return Ok(None);
    }
    sqlx::query_as(
        "SELECT interval_end, inbound, outbound, blind_zones FROM passages
         WHERE doorway = ? AND interval_end < ? ORDER BY interval_end DESC LIMIT ?",
    )
    .bind(doorway)
    .bind(before.unwrap_or(i64::MAX))
    .bind(limit)
    .fetch_all(pool)
    .await
    .map(Some)
}

/// The occupancy of a room after a passage interval in which people entered or left it.
#[derive(Debug, Serialize, FromRow, ToSchema)]
pub struct OccupancyCount {
    /// End of the passage interval (Unix time).
    pub timestamp: i64,
    /// People in the room after the interval, counted since local midnight.
    pub count: i64,
}

/// The latest `limit` occupancy rows of a room before `before` (all if `None`), newest first,
/// through the (room, timestamp) index; `None` for an unknown room.
pub async fn occupancy_page(
    pool: &SqlitePool,
    room: i64,
    before: Option<i64>,
    limit: i64,
) -> sqlx::Result<Option<Vec<OccupancyCount>>> {
    if !exists(
        pool,
        "SELECT EXISTS (SELECT 1 FROM rooms WHERE id = ?)",
        room,
    )
    .await?
    {
        return Ok(None);
    }
    sqlx::query_as(
        "SELECT timestamp, count FROM occupancy
         WHERE room = ? AND timestamp < ? ORDER BY timestamp DESC LIMIT ?",
    )
    .bind(room)
    .bind(before.unwrap_or(i64::MAX))
    .bind(limit)
    .fetch_all(pool)
    .await
    .map(Some)
}

/// Whether the row `id` exists, by an `EXISTS` query of it.
async fn exists(pool: &SqlitePool, query: &'static str, id: i64) -> sqlx::Result<bool> {
    sqlx::query_scalar(query).bind(id).fetch_one(pool).await
}
