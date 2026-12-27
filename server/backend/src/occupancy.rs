// SPDX-License-Identifier: MPL-2.0

//! Current occupancy of the rooms.

use serde::Serialize;
use sqlx::{FromRow, SqlitePool};
use utoipa::ToSchema;

use crate::config::Monitoring;
use crate::db::local_midnight;
use crate::sensors;

#[derive(Debug, Serialize, ToSchema)]
pub struct Occupancy {
    /// Sum of the room occupancies.
    pub total: i64,
    /// Rooms sorted by name.
    pub rooms: Vec<RoomOccupancy>,
    /// Number of doorways whose sensor failed: it last reported a fault or an obstructed view, or
    /// sent no report within the configured period (also without a sensor).
    pub failed_sensors: i64,
    /// Number of rooms whose occupancy exceeds their threshold.
    pub crowded_rooms: i64,
}

#[derive(Debug, Serialize, FromRow, ToSchema)]
pub struct RoomOccupancy {
    pub id: i64,
    pub name: String,
    /// People in the room, counted since local midnight. May be negative with counting errors.
    pub occupancy: i64,
    /// People who entered the room since local midnight, with the doorways' rooms.
    pub entries: i64,
    /// Number of doorways to or from the room whose sensor failed.
    pub failed_sensors: i64,
    /// Whether the occupancy exceeds the room's threshold.
    pub crowded: bool,
}

/// Occupancy of every room at `now` (Unix time): the `count` of the room's latest `occupancy` row
/// since the preceding local midnight, or 0 if there is none; and the room's entries since then,
/// from `passages`. Rows after `now` count too: passages are timed a second apart, so those of
/// reports arriving together are a little ahead of the clock (`reports::store`). Also counts the doorways whose sensor failed (against the `limits`), per room
/// and in all, and the rooms whose occupancy exceeds their threshold.
pub async fn compute(pool: &SqlitePool, limits: &Monitoring, now: i64) -> sqlx::Result<Occupancy> {
    let failed = sensors::failed_sql("?2");
    // Bound as a value, so that the range uses the (room, timestamp) index.
    let midnight = local_midnight(pool, now, 0).await?;
    let rooms: Vec<RoomOccupancy> = sqlx::query_as(&format!(
        "SELECT id, name, occupancy, entries, failed_sensors,
                threshold IS NOT NULL AND occupancy > threshold AS crowded
         FROM (SELECT r.id, r.name, r.threshold,
                      COALESCE((SELECT o.count FROM occupancy o
                                WHERE o.room = r.id AND o.timestamp > ?1
                                ORDER BY o.timestamp DESC LIMIT 1), 0) AS occupancy,
                      COALESCE((SELECT SUM(CASE WHEN d.inside_room = r.id THEN p.inbound
                                                ELSE p.outbound END)
                                FROM passages p JOIN doorways d ON d.id = p.doorway
                                WHERE p.interval_end > ?1
                                  AND (d.inside_room = r.id OR d.outside_room = r.id)), 0)
                          AS entries,
                      (SELECT COUNT(*) FROM doorways d
                       WHERE {failed} AND (d.inside_room = r.id OR d.outside_room = r.id))
                          AS failed_sensors
               FROM rooms r)
         ORDER BY name, id"
    ))
    .bind(midnight)
    .bind(sensors::report_cutoff(limits, now))
    .fetch_all(pool)
    .await?;
    let total = rooms.iter().map(|r| r.occupancy).sum();
    let crowded_rooms = rooms.iter().filter(|r| r.crowded).count() as i64;
    let failed_sensors = sqlx::query_scalar(&format!(
        "SELECT COUNT(*) FROM doorways d WHERE {}",
        sensors::failed_sql("?")
    ))
    .bind(sensors::report_cutoff(limits, now))
    .fetch_one(pool)
    .await?;
    Ok(Occupancy {
        total,
        rooms,
        failed_sensors,
        crowded_rooms,
    })
}
