// SPDX-License-Identifier: MPL-2.0

//! The status of the doorways' sensors, against the limits of the `[monitoring]` settings and the
//! released firmware.

use std::path::Path;

use serde::{Deserialize, Serialize};
use utoipa::ToSchema;

use crate::config::Monitoring;
use crate::db::Doorway;
use crate::reports::View;

/// A doorway with the status of its sensor at the time of the request.
#[derive(Debug, Serialize, ToSchema)]
pub struct DoorwayWithStatus {
    #[serde(flatten)]
    pub doorway: Doorway,
    /// No passage within the configured period, or none yet.
    pub no_passage: bool,
    /// No sensor report within the configured period, or none yet.
    pub no_report: bool,
    /// The last reported input voltage is below the lowest acceptable one.
    pub low_voltage: bool,
    /// The sensor reported another firmware version than the released one; `false` if either is
    /// unknown.
    pub outdated_firmware: bool,
}

/// The downloads that the package installs: the Android app and the firmware.
pub const DEFAULT_DOWNLOADS: &str = "/usr/share/entrylens";

/// The released firmware version, from the index in the folder `downloads` that the Android app
/// also reads (android/DESIGN.md Section 4.1). The package brings a new release and restarts the
/// server, so it is read only at start-up.
pub fn released_firmware(downloads: &Path) -> Result<String, String> {
    #[derive(Deserialize)]
    struct Index {
        version: String,
    }
    let path = downloads.join("firmware/index.json");
    let error = |e: String| format!("cannot read {}: {e}", path.display());
    let text = std::fs::read_to_string(&path).map_err(|e| error(e.to_string()))?;
    let index: Index = serde_json::from_str(&text).map_err(|e| error(e.to_string()))?;
    Ok(index.version)
}

/// SQL condition that the hardware of the sensor of the doorway `d` failed: it reports a fault, or
/// sent no report since `cutoff` (the parameter named, see [`report_cutoff`]), also when there was
/// none yet, e.g. without a sensor. The fault alarm names these doorways.
pub fn hardware_failed_sql(cutoff: &str) -> String {
    format!("(d.fault <> 0 OR d.last_report IS NULL OR d.last_report < {cutoff})")
}

/// SQL condition that the sensor of the doorway `d` failed: its hardware
/// ([`hardware_failed_sql`]), or its view is obstructed. The Monitoring warnings count these
/// doorways, as the occupancy of their rooms may be wrong.
pub fn failed_sql(cutoff: &str) -> String {
    let hardware = hardware_failed_sql(cutoff);
    format!("({hardware} OR (d.view_code & {}) <> 0)", View::OBSTRUCTED)
}

/// The time before which a sensor's last report is too old at `now`: `no_report` of
/// [`DoorwayWithStatus`].
pub fn report_cutoff(limits: &Monitoring, now: i64) -> i64 {
    now - i64::from(limits.no_report_hours) * 3600
}

impl DoorwayWithStatus {
    /// The doorway's sensor status at `now` (Unix time).
    pub fn new(doorway: Doorway, limits: &Monitoring, now: i64) -> Self {
        let older =
            |t: Option<i64>, hours: u32| t.is_none_or(|t| now - t > i64::from(hours) * 3600);
        Self {
            no_passage: older(doorway.last_passage, limits.no_passage_hours),
            no_report: older(doorway.last_report, limits.no_report_hours),
            low_voltage: doorway
                .voltage_mv
                .is_some_and(|mv| (mv as f64) < limits.min_voltage * 1000.0),
            outdated_firmware: doorway
                .firmware
                .as_ref()
                .zip(limits.firmware.as_ref())
                .is_some_and(|(reported, released)| reported != released),
            doorway,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn released_firmware_is_read_from_the_index() {
        let dir = std::env::temp_dir().join(format!("entrylens-firmware-{}", std::process::id()));
        std::fs::create_dir_all(dir.join("firmware")).unwrap();
        let index = dir.join("firmware/index.json");
        assert!(released_firmware(&dir).is_err());
        std::fs::write(&index, "{}").unwrap();
        assert!(released_firmware(&dir).is_err());
        std::fs::write(&index, r#"{"version": "1.3.0", "patches": []}"#).unwrap();
        assert_eq!(released_firmware(&dir).as_deref(), Ok("1.3.0"));
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
