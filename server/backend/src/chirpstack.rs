// SPDX-License-Identifier: MPL-2.0

//! The endpoint of ChirpStack's HTTP integration (DESIGN.md "Sensor reports"): checks who sends,
//! and logs every event; the counter and version uplinks go on to [`reports`].

use axum::body::Bytes;
use axum::extract::{Query, State};
use axum::http::{HeaderMap, StatusCode, header};
use serde::Deserialize;
use sqlx::SqlitePool;
use subtle::ConstantTimeEq;
use utoipa::IntoParams;

use crate::auth::ClientIp;
use crate::config::Chirpstack;
use crate::error::{ApiError, ApiResult, ErrorBody};
use crate::events::Events;
use crate::reports::{self, Counters, JoinEvent, Outcome, Report, Session, Stored, UplinkEvent};

/// The type of a ChirpStack event.
#[derive(Debug, Deserialize, IntoParams)]
#[into_params(parameter_in = Query)]
pub struct EventQuery {
    /// `up`, `status`, `join`, `ack`, `txack`, `log`, `location` or `integration`; only `up` is
    /// used.
    event: Option<String>,
}

/// An event of ChirpStack's HTTP integration, JSON-encoded, with the header `Authorization:
/// Bearer <token>`. The counter uplinks of known sensors are stored; other events, and uplinks of
/// unknown devices or on other FPorts, are ignored. Every event is logged.
#[utoipa::path(post, path = "/api/v1/chirpstack", tag = "chirpstack", params(EventQuery),
    request_body(content = String, content_type = "application/json",
        description = "The event, as ChirpStack encodes it in JSON"),
    responses(
        (status = 204, description = "Event received, stored or ignored"),
        (status = 400, description = "Not a JSON-encoded uplink or join event", body = ErrorBody),
        (status = 401, description = "Without the token", body = ErrorBody),
        (status = 403, description = "From an address not allowed", body = ErrorBody)))]
pub async fn chirpstack_event(
    State(pool): State<SqlitePool>,
    State(chirpstack): State<Chirpstack>,
    State(events): State<Events>,
    client: ClientIp,
    headers: HeaderMap,
    Query(query): Query<EventQuery>,
    body: Bytes,
) -> ApiResult<StatusCode> {
    // Escaped: anyone can send it, and a line break would forge a log line, e.g. for fail2ban.
    let event = query.event.as_deref().unwrap_or("unknown").escape_debug();
    // Raw, for checking the decoding; bytes outside printable ASCII (e.g. Protobuf) escaped.
    tracing::debug!("ChirpStack {event} event: {}", body.escape_ascii());
    if !chirpstack.allow.is_empty() && !client.0.is_some_and(|ip| chirpstack.allow.contains(&ip)) {
        tracing::warn!("ChirpStack {event} event refused: {client} is not allowed");
        return Err(ApiError::new(StatusCode::FORBIDDEN, "not allowed"));
    }
    if let Err(reason) = check_token(chirpstack.token.as_deref(), &headers) {
        tracing::warn!("ChirpStack {event} event refused: {reason}");
        return Err(ApiError::new(
            StatusCode::UNAUTHORIZED,
            "a valid token is needed",
        ));
    }
    match query.event.as_deref() {
        Some("up") => uplink(&pool, &events, &body).await?,
        Some("join") => join(&pool, &body).await?,
        _ => tracing::info!("ChirpStack {event} event ignored"),
    }
    Ok(StatusCode::NO_CONTENT)
}

/// Parses a JSON event; a body that is not one is logged and refused.
fn parse_event<T: serde::de::DeserializeOwned>(event: &str, body: &[u8]) -> ApiResult<T> {
    serde_json::from_slice(body).map_err(|e| {
        // A JSON event is an object; Protobuf starts with a field tag, mostly 0x0a.
        let hint = if body.trim_ascii_start().starts_with(b"{") {
            ""
        } else {
            " (not JSON: is ChirpStack's payload encoding set to Protobuf?)"
        };
        let message = format!("not a JSON {event} event: {e}{hint}");
        tracing::warn!("ChirpStack {message}");
        ApiError::bad_request(message)
    })
}

/// Checks the `Authorization: Bearer <token>` header; the error says what is wrong with it.
fn check_token(token: Option<&str>, headers: &HeaderMap) -> Result<(), &'static str> {
    let token = token.ok_or("no [chirpstack] token is set")?;
    let value = headers
        .get(header::AUTHORIZATION)
        .ok_or("no Authorization header")?
        .to_str()
        .map_err(|_| "the Authorization header is not text")?;
    let given = value
        .strip_prefix("Bearer ")
        .ok_or("the Authorization header does not start with \"Bearer \"")?;
    // In constant time, so that the time taken tells nothing about the token.
    if !bool::from(given.as_bytes().ct_eq(token.as_bytes())) {
        return Err("wrong token");
    }
    Ok(())
}

/// Logs a join: the sensor rebooted, or rejoined after its uplinks went unanswered. Frequent
/// joins point to power trouble, watchdog resets or a weak radio link.
async fn join(pool: &SqlitePool, body: &[u8]) -> ApiResult<()> {
    let event: JoinEvent = parse_event("join", body)?;
    let dev_eui = event.device_info.dev_eui();
    let dev_addr = event.dev_addr.to_ascii_uppercase();
    match reports::doorway_of(pool, &dev_eui).await? {
        Some(doorway) => tracing::info!("{dev_eui} (doorway {doorway}): joined, {dev_addr}"),
        None => tracing::info!("{dev_eui}: joined, {dev_addr}; no doorway has this DevEUI"),
    }
    Ok(())
}

/// Stores a counter uplink (and tells the pages, unless it was a duplicate), or the firmware
/// version of a version uplink.
async fn uplink(pool: &SqlitePool, events: &Events, body: &[u8]) -> ApiResult<()> {
    let event: UplinkEvent = parse_event("up", body)?;
    let dev_eui = event.device_info.dev_eui();
    let payload = event.payload();
    match (event.f_port, payload) {
        (reports::COUNTERS_PORT, Some(payload)) => {
            let Some(counters) = Counters::decode(&payload) else {
                tracing::warn!(
                    "{dev_eui}: counter uplink of {} bytes ignored",
                    payload.len()
                );
                return Ok(());
            };
            let report = Report {
                dev_eui,
                session: Session {
                    dev_addr: event.dev_addr.to_ascii_uppercase(),
                    f_cnt: event.f_cnt,
                    inward: counters.inward,
                    outward: counters.outward,
                },
                fault: counters.fault,
                view: counters.view,
                voltage_mv: counters.voltage_mv,
            };
            let stored = reports::store(pool, &report, crate::now()).await?;
            if stored.is_some_and(|s| s.outcome != Outcome::Duplicate) {
                events.changed();
            }
            log_report(&report, stored);
        }
        (reports::VERSION_PORT, Some(payload)) => {
            let Some(version) = reports::firmware_version(&payload) else {
                let text = payload.escape_ascii();
                tracing::warn!("{dev_eui}: version uplink \"{text}\" ignored");
                return Ok(());
            };
            // Logged with quotes: the text is the sensor's, and could pass for a failed login
            match reports::store_firmware(pool, &dev_eui, &version).await? {
                Some(doorway) => {
                    events.changed();
                    tracing::info!("{dev_eui} (doorway {doorway}): firmware {version:?}");
                }
                None => {
                    tracing::info!("{dev_eui}: firmware {version:?}; no doorway has this DevEUI")
                }
            }
        }
        (0, _) => tracing::info!("{dev_eui}: uplink with MAC commands only"),
        (port, _) => tracing::warn!("{dev_eui}: uplink on FPort {port} ignored"),
    }
    Ok(())
}

fn log_report(report: &Report, stored: Option<Stored>) {
    let (dev_eui, s) = (&report.dev_eui, &report.session);
    let Some(stored) = stored else {
        tracing::warn!("{dev_eui}: report ignored, no doorway has this DevEUI");
        return;
    };
    let doorway = stored.doorway;
    let counters = format!(
        "inward {}, outward {}, fault {}, {}{} blind zones, {} mV",
        s.inward,
        s.outward,
        report.fault,
        if report.view.obstructed() {
            "view obstructed, "
        } else {
            ""
        },
        report.view.blind_zones(),
        report.voltage_mv.unwrap_or(0)
    );
    match stored.outcome {
        Outcome::Duplicate => {
            tracing::info!("{dev_eui} (doorway {doorway}): duplicate frame {}", s.f_cnt)
        }
        Outcome::Baseline => {
            tracing::info!("{dev_eui} (doorway {doorway}): first report, {counters}")
        }
        Outcome::Passages {
            new_session: true, ..
        } => tracing::info!(
            "{dev_eui} (doorway {doorway}): new session {}, {counters}",
            s.dev_addr
        ),
        Outcome::Passages { .. } => {
            tracing::info!("{dev_eui} (doorway {doorway}): {counters}")
        }
    }
}
