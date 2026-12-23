// SPDX-License-Identifier: MPL-2.0

//! Entrylens application server: rooms, doorways and passages in SQLite, served over a REST API
//! together with the embedded web frontend.

pub mod alarms;
pub mod api;
pub mod auth;
pub mod chirpstack;
pub mod config;
pub mod db;
pub mod error;
pub mod events;
pub mod occupancy;
pub mod reports;
pub mod sensors;
pub mod timelines;
mod web;

use std::sync::Arc;
use std::time::Duration;

use axum::Router;
use axum::extract::{DefaultBodyLimit, FromRef};
use axum::http::{HeaderValue, Method, StatusCode, Uri, header};
use sqlx::SqlitePool;
use tower_http::set_header::SetResponseHeaderLayer;
use tower_http::timeout::TimeoutLayer;
use tower_http::trace::TraceLayer;

use auth::Throttle;
use config::{Chirpstack, Http, Monitoring};
use events::Events;

/// What the request handlers need; each extracts its part with `State`.
#[derive(Clone)]
pub struct AppState {
    pub pool: SqlitePool,
    /// The limits of the sensor status.
    pub monitoring: Monitoring,
    /// ChirpStack's HTTP integration.
    pub chirpstack: Chirpstack,
    /// The live updates of the web pages.
    pub events: Events,
    /// The cookies, the reverse proxy and the login sessions.
    pub http: Http,
    /// The failed logins.
    pub throttle: Arc<Throttle>,
}

impl FromRef<AppState> for SqlitePool {
    fn from_ref(state: &AppState) -> Self {
        state.pool.clone()
    }
}

impl FromRef<AppState> for Monitoring {
    fn from_ref(state: &AppState) -> Self {
        state.monitoring.clone()
    }
}

impl FromRef<AppState> for Chirpstack {
    fn from_ref(state: &AppState) -> Self {
        state.chirpstack.clone()
    }
}

impl FromRef<AppState> for Http {
    fn from_ref(state: &AppState) -> Self {
        state.http.clone()
    }
}

impl FromRef<AppState> for Events {
    fn from_ref(state: &AppState) -> Self {
        state.events.clone()
    }
}

/// What the pages may load: only this site's scripts, styles (and Ant Design's inline ones),
/// images and connections; never framed by another site.
const CONTENT_SECURITY_POLICY: &str = "default-src 'self'; style-src 'self' 'unsafe-inline'; \
    img-src 'self' data:; object-src 'none'; base-uri 'none'; form-action 'self'; \
    frame-ancestors 'none'";

/// Largest request body: the API's JSON is small, and ChirpStack's events a few kilobytes.
const MAX_BODY: usize = 64 * 1024;

/// The complete HTTP application: REST API, health endpoints and the embedded frontend. `title`
/// is the name of the site, filled into the frontend's `index.html`.
pub fn app(state: AppState, title: &str) -> Router {
    let frontend = Arc::new(web::Frontend::new(title));
    let secure = state.http.secure_cookies;
    let header =
        |name, value| SetResponseHeaderLayer::if_not_present(name, HeaderValue::from_static(value));
    let app = api::router(&state)
        .fallback(move |method: Method, uri: Uri| web::static_file(method, uri, frontend.clone()))
        .layer(DefaultBodyLimit::max(MAX_BODY))
        // Until the response starts: the event streams go on.
        .layer(TimeoutLayer::with_status_code(
            StatusCode::REQUEST_TIMEOUT,
            Duration::from_secs(30),
        ))
        .layer(header(
            header::CONTENT_SECURITY_POLICY,
            CONTENT_SECURITY_POLICY,
        ))
        .layer(header(header::X_CONTENT_TYPE_OPTIONS, "nosniff"))
        .layer(header(header::REFERRER_POLICY, "no-referrer"));
    // HTTPS only, from now on, for a year; not in development over plain HTTP.
    let app = if secure {
        app.layer(header(
            header::STRICT_TRANSPORT_SECURITY,
            "max-age=31536000",
        ))
    } else {
        app
    };
    // Requests at the debug level (RUST_LOG=debug), server errors at the error level.
    app.layer(TraceLayer::new_for_http()).with_state(state)
}

/// Current Unix time in seconds.
pub fn now() -> i64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_secs() as i64)
        .unwrap_or_default()
}
