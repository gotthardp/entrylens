// SPDX-License-Identifier: MPL-2.0

//! Sensor reports (DESIGN.md "Sensor reports"): the uplinks of ChirpStack's `up` events, decoded,
//! turned into passages with the doorway's session, and stored with the sensor status and the
//! derived `occupancy` and `daily` rows.

use base64::Engine;
use serde::Deserialize;
use sqlx::{Sqlite, SqlitePool, Transaction};

use crate::db::local_midnight;

/// FPort of the counter uplink (firmware DESIGN.md Section 4.3).
pub const COUNTERS_PORT: u32 = 1;
/// FPort of the firmware version uplink, sent after each join.
pub const VERSION_PORT: u32 = 2;

/// The parts of a ChirpStack `up` event that the server uses. ChirpStack leaves out fields with
/// default values (e.g. `fCnt` 0, and `fPort` and `data` of an uplink with MAC commands only).
#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct UplinkEvent {
    pub device_info: DeviceInfo,
    #[serde(default)]
    pub dev_addr: String,
    #[serde(default)]
    pub f_cnt: u32,
    #[serde(default)]
    pub f_port: u32,
    /// The application payload, base64.
    #[serde(default)]
    pub data: String,
}

/// The parts of a ChirpStack `join` event that the server uses: the device joined, with a new
/// DevAddr. Only logged; the new session shows in the next uplink (see [`outcome`]).
#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct JoinEvent {
    pub device_info: DeviceInfo,
    #[serde(default)]
    pub dev_addr: String,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct DeviceInfo {
    /// 16 hex digits, lower case.
    pub dev_eui: String,
}

impl DeviceInfo {
    /// The DevEUI as the doorways store it, in upper case.
    pub fn dev_eui(&self) -> String {
        self.dev_eui.to_ascii_uppercase()
    }
}

impl UplinkEvent {
    /// The decoded payload; `None` if it is not base64.
    pub fn payload(&self) -> Option<Vec<u8>> {
        base64::engine::general_purpose::STANDARD
            .decode(&self.data)
            .ok()
    }
}

/// The firmware version of a version uplink: printable ASCII, at most 32 bytes (firmware
/// DESIGN.md Section 4.3), without trailing NULs or spaces; `None` for anything else.
pub fn firmware_version(payload: &[u8]) -> Option<String> {
    let text = std::str::from_utf8(payload).ok()?;
    let text = text.trim_end_matches(['\0', ' ']);
    let valid =
        !text.is_empty() && text.len() <= 32 && text.bytes().all(|b| (0x20..0x7F).contains(&b));
    valid.then(|| text.to_owned())
}

/// Stores the firmware `version` that the sensor `dev_eui` reported after it joined; the id of
/// its doorway, `None` if no doorway has it.
pub async fn store_firmware(
    pool: &SqlitePool,
    dev_eui: &str,
    version: &str,
) -> sqlx::Result<Option<i64>> {
    sqlx::query_scalar("UPDATE doorways SET firmware = ? WHERE dev_eui = ? RETURNING id")
        .bind(version)
        .bind(dev_eui)
        .fetch_optional(pool)
        .await
}

/// The view code of a sensor (firmware DESIGN.md Section 4.4): bit 7 = view obstructed, bit 6
/// unused, bits 0 to 5 = number of blind zones.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct View(pub u8);

impl View {
    /// The bit of an obstructed view.
    pub const OBSTRUCTED: u8 = 0x80;

    pub fn obstructed(self) -> bool {
        self.0 & Self::OBSTRUCTED != 0
    }

    /// The most zones of the 64 without a reading, on average over 10 s, since the previous
    /// report; 63 also stands for 64.
    pub fn blind_zones(self) -> u8 {
        self.0 & 0x3f
    }
}

/// The contents of a counter uplink.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Counters {
    /// Passages inward since the sensor's session started.
    pub inward: u32,
    /// Passages outward since then.
    pub outward: u32,
    /// Fault code, a bit mask of the hardware faults; 0 = no fault.
    pub fault: u8,
    /// What the sensor sees.
    pub view: View,
    /// Input voltage in mV; `None` if the sensor could not measure it (reported as 0).
    pub voltage_mv: Option<u16>,
}

impl Counters {
    /// Decodes the 12-byte, big-endian payload; `None` for any other length.
    pub fn decode(payload: &[u8]) -> Option<Self> {
        let p: &[u8; 12] = payload.try_into().ok()?;
        let voltage_mv = u16::from_be_bytes([p[10], p[11]]);
        Some(Self {
            inward: u32::from_be_bytes([p[0], p[1], p[2], p[3]]),
            outward: u32::from_be_bytes([p[4], p[5], p[6], p[7]]),
            fault: p[8],
            view: View(p[9]),
            voltage_mv: (voltage_mv != 0).then_some(voltage_mv),
        })
    }
}

/// The LoRaWAN session of a report and the sensor's counters in it.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Session {
    /// 8 hex digits, upper case.
    pub dev_addr: String,
    pub f_cnt: u32,
    pub inward: u32,
    pub outward: u32,
}

/// What a report means against the doorway's stored session.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Outcome {
    /// Already stored; ignored.
    Duplicate,
    /// The first report of the doorway's sensor: its counters become the baseline.
    Baseline,
    /// The passages since the previous report; `new_session` when the sensor counts from zero
    /// again (after a reboot or a rejoin).
    Passages {
        inbound: u32,
        outbound: u32,
        new_session: bool,
    },
}

impl Outcome {
    /// The passages inward and outward, if any.
    pub fn passages(self) -> Option<(u32, u32)> {
        match self {
            Self::Passages {
                inbound, outbound, ..
            } if inbound > 0 || outbound > 0 => Some((inbound, outbound)),
            _ => None,
        }
    }
}

/// The meaning of `report` after the doorway's `stored` session. A report from the same DevAddr
/// with a higher frame counter continues the session; one with an equal frame counter is a
/// duplicate. Anything else starts a new session, in which the sensor counts from zero: another
/// DevAddr (ChirpStack assigns one at each join), a lower frame counter, or a counter lower than
/// the stored one (the frame counter alone does not tell: after a server outage a new session's
/// may already exceed the stored one, if ChirpStack happened to assign the same DevAddr).
pub fn outcome(stored: Option<&Session>, report: &Session) -> Outcome {
    let Some(stored) = stored else {
        return Outcome::Baseline;
    };
    if report.dev_addr == stored.dev_addr {
        if report.f_cnt == stored.f_cnt {
            return Outcome::Duplicate;
        }
        if report.f_cnt > stored.f_cnt
            && report.inward >= stored.inward
            && report.outward >= stored.outward
        {
            return Outcome::Passages {
                inbound: report.inward - stored.inward,
                outbound: report.outward - stored.outward,
                new_session: false,
            };
        }
    }
    Outcome::Passages {
        inbound: report.inward,
        outbound: report.outward,
        new_session: true,
    }
}

/// A counter report as received.
#[derive(Debug, Clone)]
pub struct Report {
    pub dev_eui: String,
    pub session: Session,
    pub fault: u8,
    pub view: View,
    pub voltage_mv: Option<u16>,
}

/// What [`store`] did with a report.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Stored {
    pub doorway: i64,
    pub outcome: Outcome,
    /// The `interval_end` of the stored passages, if there were any.
    pub time: Option<i64>,
}

/// The id of the doorway with the sensor `dev_eui`, if any.
pub async fn doorway_of(pool: &SqlitePool, dev_eui: &str) -> sqlx::Result<Option<i64>> {
    sqlx::query_scalar("SELECT id FROM doorways WHERE dev_eui = ?")
        .bind(dev_eui)
        .fetch_optional(pool)
        .await
}

#[derive(sqlx::FromRow)]
struct DoorwaySession {
    id: i64,
    inside_room: i64,
    outside_room: Option<i64>,
    dev_addr: Option<String>,
    f_cnt: Option<i64>,
    inbound_total: Option<i64>,
    outbound_total: Option<i64>,
}

impl DoorwaySession {
    fn session(&self) -> Option<Session> {
        Some(Session {
            dev_addr: self.dev_addr.clone()?,
            f_cnt: u32::try_from(self.f_cnt?).ok()?,
            inward: u32::try_from(self.inbound_total?).ok()?,
            outward: u32::try_from(self.outbound_total?).ok()?,
        })
    }
}

/// Stores a counter report received at `now` (Unix time): the doorway's sensor status and
/// session, and its passages with the derived `occupancy` and `daily` rows, all in one
/// transaction. `None` if no doorway has the report's DevEUI. A report without passages gets a
/// `passages` row, but no derived ones, if it has blind zones: a blind sensor counts nobody.
///
/// The passages are timed at `now`, but at least a second after the latest stored row, so that
/// they never arrive out of order (even if the clock steps back) and no two share a time: the
/// `occupancy` and `daily` rows are then only ever appended to.
pub async fn store(pool: &SqlitePool, report: &Report, now: i64) -> sqlx::Result<Option<Stored>> {
    // IMMEDIATE: concurrent reports wait for each other, rather than failing when the reading
    // transaction starts to write.
    let mut tx = pool.begin_with("BEGIN IMMEDIATE").await?;
    let Some(doorway): Option<DoorwaySession> = sqlx::query_as(
        "SELECT id, inside_room, outside_room, dev_addr, f_cnt, inbound_total, outbound_total
         FROM doorways WHERE dev_eui = ?",
    )
    .bind(&report.dev_eui)
    .fetch_optional(&mut *tx)
    .await?
    else {
        return Ok(None);
    };
    let outcome = outcome(doorway.session().as_ref(), &report.session);
    let mut stored = Stored {
        doorway: doorway.id,
        outcome,
        time: None,
    };
    if outcome == Outcome::Duplicate {
        return Ok(Some(stored));
    }

    let s = &report.session;
    sqlx::query(
        "UPDATE doorways SET fault = ?, view_code = ?, voltage_mv = ?, last_report = ?, dev_addr = ?,
                f_cnt = ?, inbound_total = ?, outbound_total = ?
         WHERE id = ?",
    )
    .bind(report.fault)
    .bind(report.view.0)
    .bind(report.voltage_mv)
    .bind(now)
    .bind(&s.dev_addr)
    .bind(s.f_cnt)
    .bind(s.inward)
    .bind(s.outward)
    .bind(doorway.id)
    .execute(&mut *tx)
    .await?;

    let passages = outcome.passages();
    let blind_zones = report.view.blind_zones();
    if passages.is_none() && blind_zones == 0 {
        tx.commit().await?;
        return Ok(Some(stored));
    }
    let latest: Option<i64> = sqlx::query_scalar("SELECT MAX(interval_end) FROM passages")
        .fetch_one(&mut *tx)
        .await?;
    let time = latest.map_or(now, |t| now.max(t + 1));
    let (inbound, outbound) = passages.unwrap_or((0, 0));
    sqlx::query(
        "INSERT INTO passages (doorway, interval_end, inbound, outbound, blind_zones)
         VALUES (?, ?, ?, ?, ?)",
    )
    .bind(doorway.id)
    .bind(time)
    .bind(inbound)
    .bind(outbound)
    .bind(blind_zones)
    .execute(&mut *tx)
    .await?;
    if passages.is_some() {
        let (inbound, outbound) = (i64::from(inbound), i64::from(outbound));
        add_occupancy(
            &mut tx,
            (doorway.inside_room, doorway.outside_room),
            (inbound, outbound),
            time,
        )
        .await?;
        stored.time = Some(time);
    }
    tx.commit().await?;
    Ok(Some(stored))
}

/// Appends the `occupancy` rows of a doorway's passages at `time`, later than every stored row,
/// and updates the `daily` rows of the rooms and of the total. The values match those that
/// `demo/check.sql` recomputes from the passages.
async fn add_occupancy(
    tx: &mut Transaction<'_, Sqlite>,
    (inside, outside): (i64, Option<i64>),
    (inbound, outbound): (i64, i64),
    time: i64,
) -> sqlx::Result<()> {
    // A passage interval belongs to the local day in which it lies, i.e. of its end - 1 s.
    let day = local_midnight(&mut **tx, time - 1, 0).await?;
    // Per room: the change of the occupancy and the entries.
    let mut rooms = vec![(inside, inbound - outbound, inbound)];
    if let Some(outside) = outside {
        rooms.push((outside, outbound - inbound, outbound));
    }
    for (room, change, entries) in rooms {
        let count: i64 = sqlx::query_scalar(
            "INSERT INTO occupancy (room, timestamp, count)
             SELECT ?1, ?2, ?3 + COALESCE((SELECT count FROM occupancy
                                           WHERE room = ?1 AND timestamp > ?4 AND timestamp < ?2
                                           ORDER BY timestamp DESC LIMIT 1), 0)
             RETURNING count",
        )
        .bind(room)
        .bind(time)
        .bind(change)
        .bind(day)
        .fetch_one(&mut **tx)
        .await?;
        add_daily(tx, Some(room), day, count, Some(entries), time).await?;
    }
    // The total: the sum of the rooms' latest counts of the day. It has no entries: visitors can
    // leave and come back, so how many came is not known.
    let total: i64 = sqlx::query_scalar(
        "SELECT COALESCE(SUM((SELECT o.count FROM occupancy o
                              WHERE o.room = r.id AND o.timestamp > ?1 AND o.timestamp <= ?2
                              ORDER BY o.timestamp DESC LIMIT 1)), 0)
         FROM rooms r",
    )
    .bind(day)
    .bind(time)
    .fetch_one(&mut **tx)
    .await?;
    add_daily(tx, None, day, total, None, time).await
}

/// Adds the occupancy `count` at `time` and the `entries` to the `daily` row of `room` (`None`
/// for the total, which has no entries) and `day`, creating it if needed.
async fn add_daily(
    tx: &mut Transaction<'_, Sqlite>,
    room: Option<i64>,
    day: i64,
    count: i64,
    entries: Option<i64>,
    time: i64,
) -> sqlx::Result<()> {
    let last_entry = entries.is_some_and(|e| e > 0).then_some(time);
    let updated = sqlx::query(
        "UPDATE daily SET peak = MAX(peak, ?1), entries = entries + ?2,
                          last_entry = COALESCE(?3, last_entry)
         WHERE day = ?4 AND room IS ?5",
    )
    .bind(count)
    .bind(entries)
    .bind(last_entry)
    .bind(day)
    .bind(room)
    .execute(&mut **tx)
    .await?;
    if updated.rows_affected() == 0 {
        // The peak is at least 0, the occupancy at midnight.
        sqlx::query(
            "INSERT INTO daily (room, day, peak, entries, last_entry)
             VALUES (?, ?, MAX(0, ?), ?, ?)",
        )
        .bind(room)
        .bind(day)
        .bind(count)
        .bind(entries)
        .bind(last_entry)
        .execute(&mut **tx)
        .await?;
    }
    Ok(())
}
