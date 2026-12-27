// SPDX-License-Identifier: MPL-2.0

//! REST API (`/api/v1`), health endpoints and the OpenAPI document.

use std::convert::Infallible;

use axum::extract::rejection::{JsonRejection, QueryRejection};
use axum::extract::{Extension, Path, Query, State};
use axum::http::{HeaderMap, StatusCode, header};
use axum::middleware::{from_fn, from_fn_with_state};
use axum::response::sse::{Event, KeepAlive, Sse};
use axum::response::{IntoResponse, Response};
use axum::routing::{get, post, put};
use axum::{Json, Router};
use futures_util::Stream;
use serde::{Deserialize, Serialize};
use sqlx::SqlitePool;
use sqlx::error::ErrorKind;
use utoipa::{IntoParams, OpenApi, ToSchema};

use crate::AppState;
use crate::auth::{self, ClientIp, Role};
use crate::chirpstack;
use crate::config::{Http, Monitoring};
use crate::db::{self, DoorwayInput, OccupancyCount, Passage, Room, RoomInput};
use crate::error::{ApiError, ApiResult, ErrorBody};
use crate::events::Events;
use crate::occupancy::{self, Occupancy};
use crate::sensors::DoorwayWithStatus;
use crate::timelines::{self, Timeline};

#[derive(OpenApi)]
#[openapi(
    info(title = "Entrylens", description = "Entrylens application server API"),
    paths(
        login,
        login_with_code,
        create_app_code,
        logout,
        get_session,
        list_rooms,
        create_room,
        update_room,
        delete_room,
        room_occupancy,
        list_doorways,
        create_doorway,
        update_doorway,
        delete_doorway,
        doorway_passages,
        get_occupancy,
        get_timeline,
        events,
        chirpstack::chirpstack_event
    )
)]
pub struct ApiDoc;

/// The routes, by who may use them. A route is for administrators unless it is put among the
/// viewers' or the public ones; `tests/api.rs` checks every path of the OpenAPI document.
pub fn router(state: &AppState) -> Router<AppState> {
    let admin = Router::new()
        .route("/rooms", get(list_rooms).post(create_room))
        .route("/rooms/{id}", put(update_room).delete(delete_room))
        .route("/rooms/{id}/occupancy", get(room_occupancy))
        .route("/doorways", get(list_doorways).post(create_doorway))
        .route("/doorways/{id}", put(update_doorway).delete(delete_doorway))
        .route("/doorways/{id}/passages", get(doorway_passages))
        .route("/app-code", post(create_app_code))
        .route_layer(from_fn_with_state(state.clone(), auth::require_admin));
    let viewer = Router::new()
        .route("/session", get(get_session))
        .route("/logout", post(logout))
        .route("/occupancy", get(get_occupancy))
        .route("/timeline", get(get_timeline))
        .route("/events", get(events))
        .route_layer(from_fn_with_state(state.clone(), auth::require_user));
    // Not ChirpStack's endpoint: it posts from a server, not a browser, with its token.
    let browser = admin
        .merge(viewer)
        .route("/login", post(login))
        .route("/login/code", post(login_with_code))
        .route_layer(from_fn(auth::same_origin));
    let v1 = browser.route("/chirpstack", post(chirpstack::chirpstack_event));
    let openapi = Router::new()
        .route("/api/openapi.json", get(openapi))
        .route_layer(from_fn_with_state(state.clone(), auth::require_admin));
    Router::new()
        .nest("/api/v1", v1)
        .merge(openapi)
        .route("/livez", get(livez))
        .route("/readyz", get(readyz))
}

/// A login.
#[derive(Debug, Deserialize, ToSchema)]
pub struct LoginInput {
    pub name: String,
    pub password: String,
}

/// A login of the Android app.
#[derive(Debug, Deserialize, ToSchema)]
pub struct CodeInput {
    /// The one-time code from the QR code.
    pub code: String,
}

/// A one-time code that logs in the Android app.
#[derive(Debug, Serialize, ToSchema)]
pub struct AppCode {
    pub code: String,
    /// How long the code is valid, in seconds.
    pub valid_seconds: i64,
}

/// The logged-in user, and the server's version (shown only to them).
#[derive(Debug, Serialize, ToSchema)]
pub struct SessionInfo {
    pub name: String,
    pub role: Role,
    pub version: &'static str,
}

impl From<&auth::User> for SessionInfo {
    fn from(user: &auth::User) -> Self {
        Self {
            name: user.name.clone(),
            role: user.role,
            version: env!("CARGO_PKG_VERSION"),
        }
    }
}

/// Starts a session, in a cookie. Failed logins are throttled per client address and per user
/// name (see `auth::Throttle`), and logged with the address, e.g. for fail2ban.
#[utoipa::path(post, path = "/api/v1/login", tag = "session", request_body = LoginInput,
    responses(
        (status = 200, description = "Logged in; the session cookie is set", body = SessionInfo),
        (status = 401, description = "Wrong name or password", body = ErrorBody),
        (status = 429, description = "Too many failed logins; try again after `Retry-After` \
            seconds", body = ErrorBody)))]
async fn login(
    State(state): State<AppState>,
    client: ClientIp,
    input: Result<Json<LoginInput>, JsonRejection>,
) -> ApiResult<Response> {
    let Json(input) = input?;
    let refused = || ApiError::new(StatusCode::UNAUTHORIZED, "wrong name or password");
    let Ok(name) = auth::valid_name(&input.name) else {
        // No user has such a name. It may be long, so it is neither remembered nor logged.
        tracing::warn!("login as \"(invalid name)\" from {client} failed");
        return Err(refused());
    };
    let keys = [
        format!("address {client}"),
        format!("name {}", name.to_lowercase()),
    ];
    let turn = state.throttle.turn().await;
    let now = crate::now();
    let wait = state.throttle.wait(&keys, now);
    if wait > 0 {
        tracing::warn!("login as {name:?} from {client} refused: too many failed logins");
        let error = ApiError::new(
            StatusCode::TOO_MANY_REQUESTS,
            "too many failed logins, try again later",
        );
        return Ok(([(header::RETRY_AFTER, wait.to_string())], error).into_response());
    }
    state.throttle.failed(&keys, now);
    let Some(user) = auth::check_login(&state.pool, name, &input.password, turn).await? else {
        tracing::warn!("login as {name:?} from {client} failed");
        return Err(refused());
    };
    state.throttle.succeeded(&keys);
    let token = auth::create_session(&state.pool, user.id, now).await?;
    tracing::info!("{} ({}) logged in from {client}", user.name, user.role);
    logged_in(&state, &user, &token, now).await
}

/// The answer to a login: the new session's cookie, and its user. Also deletes the ended sessions.
async fn logged_in(
    state: &AppState,
    user: &auth::User,
    token: &str,
    now: i64,
) -> ApiResult<Response> {
    auth::purge_sessions(&state.pool, &state.http, now).await?;
    let cookie = auth::session_cookie(token, &state.http);
    Ok((
        [(header::SET_COOKIE, cookie)],
        Json(SessionInfo::from(user)),
    )
        .into_response())
}

/// Starts a session of the Android app, in a cookie, with a one-time code that an administrator's
/// page showed. Refused codes are logged but not throttled: 256 random bits cannot be guessed.
#[utoipa::path(post, path = "/api/v1/login/code", tag = "session", request_body = CodeInput,
    responses(
        (status = 200, description = "Logged in; the session cookie is set", body = SessionInfo),
        (status = 401, description = "The code is unknown, used or expired", body = ErrorBody)))]
async fn login_with_code(
    State(state): State<AppState>,
    client: ClientIp,
    input: Result<Json<CodeInput>, JsonRejection>,
) -> ApiResult<Response> {
    let Json(input) = input?;
    let now = crate::now();
    let Some((user, token)) = auth::use_login_code(&state.pool, &input.code, now).await? else {
        tracing::warn!("login with an app login code from {client} failed");
        return Err(ApiError::new(
            StatusCode::UNAUTHORIZED,
            "the code was already used or has expired",
        ));
    };
    tracing::info!(
        "{} ({}) logged in from {client} with an app login code",
        user.name,
        user.role
    );
    state.events.code_used();
    logged_in(&state, &user, &token, now).await
}

/// Makes a one-time code that logs the Android app in as the administrator, for the QR code.
#[utoipa::path(post, path = "/api/v1/app-code", tag = "session",
    responses((status = 201, description = "Code created", body = AppCode)))]
async fn create_app_code(
    State(pool): State<SqlitePool>,
    Extension(session): Extension<auth::Session>,
) -> ApiResult<(StatusCode, Json<AppCode>)> {
    let code = auth::create_login_code(&pool, session.user.id, crate::now()).await?;
    let valid_seconds = auth::LOGIN_CODE_LIFETIME;
    Ok((
        StatusCode::CREATED,
        Json(AppCode {
            code,
            valid_seconds,
        }),
    ))
}

#[utoipa::path(post, path = "/api/v1/logout", tag = "session",
    responses((status = 204, description = "Logged out; the session cookie is removed")))]
async fn logout(
    State(pool): State<SqlitePool>,
    State(http): State<Http>,
    Extension(session): Extension<auth::Session>,
) -> ApiResult<Response> {
    auth::end_session(&pool, &session.token).await?;
    tracing::info!("{} logged out", session.user.name);
    let cookie = auth::cleared_cookie(&http);
    Ok((StatusCode::NO_CONTENT, [(header::SET_COOKIE, cookie)]).into_response())
}

/// The logged-in user. A page that stays open, such as a wall screen, keeps its login: while it
/// has its live update stream open, its checks of the session (hourly) renew it, and its cookie.
#[utoipa::path(get, path = "/api/v1/session", tag = "session",
    responses((status = 200, description = "The logged-in user", body = SessionInfo)))]
async fn get_session(
    State(pool): State<SqlitePool>,
    State(http): State<Http>,
    State(events): State<Events>,
    Extension(session): Extension<auth::Session>,
    headers: HeaderMap,
) -> ApiResult<Response> {
    let info = Json(SessionInfo::from(&session.user));
    if !events.is_open(&session.token) {
        return Ok(info.into_response());
    }
    auth::renew_session(&pool, &session.token, crate::now()).await?;
    let cookie = auth::renewed_cookie(&headers, &http);
    Ok((cookie.map(|c| [(header::SET_COOKIE, c)]), info).into_response())
}

/// How many rows a page of raw data has.
const PAGE_ROWS: i64 = 100;

/// Where a page of raw data starts.
#[derive(Debug, Deserialize, IntoParams)]
#[into_params(parameter_in = Query)]
struct PageQuery {
    /// Only rows before this Unix time: that of the last row of the previous page; missing for
    /// the latest rows.
    before: Option<i64>,
}

/// The kind of constraint a database error violated, if any.
fn violation(e: &sqlx::Error) -> Option<ErrorKind> {
    e.as_database_error().map(|d| d.kind())
}

fn room_error(e: sqlx::Error, name: &str) -> ApiError {
    match violation(&e) {
        Some(ErrorKind::UniqueViolation) => {
            ApiError::conflict(format!("a room named \"{name}\" already exists"))
        }
        _ => e.into(),
    }
}

fn doorway_error(e: sqlx::Error) -> ApiError {
    match violation(&e) {
        Some(ErrorKind::ForeignKeyViolation) => ApiError::bad_request("unknown room"),
        Some(ErrorKind::UniqueViolation) if e.to_string().contains("dev_eui") => {
            ApiError::conflict("the DevEUI is used by another doorway")
        }
        Some(ErrorKind::UniqueViolation) => ApiError::conflict(
            "another doorway connects the same rooms with the same note: give one of them a \
             different note",
        ),
        _ => e.into(),
    }
}

#[utoipa::path(get, path = "/api/v1/rooms", tag = "rooms",
    responses((status = 200, description = "Rooms sorted by name", body = [Room])))]
async fn list_rooms(State(pool): State<SqlitePool>) -> ApiResult<Json<Vec<Room>>> {
    Ok(Json(db::list_rooms(&pool).await?))
}

#[utoipa::path(post, path = "/api/v1/rooms", tag = "rooms", request_body = RoomInput,
    responses(
        (status = 201, description = "Room created", body = Room),
        (status = 400, description = "Invalid name or threshold", body = ErrorBody),
        (status = 409, description = "Duplicate name", body = ErrorBody)))]
async fn create_room(
    State(pool): State<SqlitePool>,
    State(events): State<Events>,
    input: Result<Json<RoomInput>, JsonRejection>,
) -> ApiResult<(StatusCode, Json<Room>)> {
    let Json(input) = input?;
    let name = input.valid_name().map_err(ApiError::bad_request)?;
    let threshold = input.valid_threshold().map_err(ApiError::bad_request)?;
    let room = db::create_room(&pool, name, threshold)
        .await
        .map_err(|e| room_error(e, name))?;
    events.changed();
    Ok((StatusCode::CREATED, Json(room)))
}

#[utoipa::path(put, path = "/api/v1/rooms/{id}", tag = "rooms", request_body = RoomInput,
    params(("id" = i64, Path, description = "Room id")),
    responses(
        (status = 200, description = "Room updated", body = Room),
        (status = 400, description = "Invalid name or threshold", body = ErrorBody),
        (status = 404, description = "Unknown room", body = ErrorBody),
        (status = 409, description = "Duplicate name", body = ErrorBody)))]
async fn update_room(
    State(pool): State<SqlitePool>,
    State(events): State<Events>,
    Path(id): Path<i64>,
    input: Result<Json<RoomInput>, JsonRejection>,
) -> ApiResult<Json<Room>> {
    let Json(input) = input?;
    let name = input.valid_name().map_err(ApiError::bad_request)?;
    let threshold = input.valid_threshold().map_err(ApiError::bad_request)?;
    let room = db::update_room(&pool, id, name, threshold)
        .await
        .map_err(|e| room_error(e, name))?
        .ok_or_else(|| ApiError::not_found("unknown room"))?;
    events.changed();
    Ok(Json(room))
}

#[utoipa::path(delete, path = "/api/v1/rooms/{id}", tag = "rooms",
    params(("id" = i64, Path, description = "Room id")),
    responses(
        (status = 204, description = "Room deleted"),
        (status = 404, description = "Unknown room", body = ErrorBody),
        (status = 409, description = "Room used by a doorway", body = ErrorBody)))]
async fn delete_room(
    State(pool): State<SqlitePool>,
    State(events): State<Events>,
    Path(id): Path<i64>,
) -> ApiResult<StatusCode> {
    match db::delete_room(&pool, id).await {
        Ok(true) => {
            events.changed();
            Ok(StatusCode::NO_CONTENT)
        }
        Ok(false) => Err(ApiError::not_found("unknown room")),
        Err(e) if violation(&e) == Some(ErrorKind::ForeignKeyViolation) => {
            Err(ApiError::conflict("the room is used by a doorway"))
        }
        Err(e) => Err(e.into()),
    }
}

#[utoipa::path(get, path = "/api/v1/rooms/{id}/occupancy", tag = "rooms",
    params(("id" = i64, Path, description = "Room id"), PageQuery),
    responses(
        (status = 200, description = "A page of the room's occupancy values, newest first: the \
            100 latest before the given time; empty after the oldest", body = [OccupancyCount]),
        (status = 400, description = "Invalid time", body = ErrorBody),
        (status = 404, description = "Unknown room", body = ErrorBody)))]
async fn room_occupancy(
    State(pool): State<SqlitePool>,
    Path(id): Path<i64>,
    query: Result<Query<PageQuery>, QueryRejection>,
) -> ApiResult<Json<Vec<OccupancyCount>>> {
    let Query(PageQuery { before }) = query?;
    db::occupancy_page(&pool, id, before, PAGE_ROWS)
        .await?
        .map(Json)
        .ok_or_else(|| ApiError::not_found("unknown room"))
}

#[utoipa::path(get, path = "/api/v1/doorways", tag = "doorways",
    responses((status = 200, description = "Doorways sorted by inside room, then outside room",
        body = [DoorwayWithStatus])))]
async fn list_doorways(
    State(pool): State<SqlitePool>,
    State(limits): State<Monitoring>,
) -> ApiResult<Json<Vec<DoorwayWithStatus>>> {
    let now = crate::now();
    let doorways = db::list_doorways(&pool).await?;
    Ok(Json(
        doorways
            .into_iter()
            .map(|d| DoorwayWithStatus::new(d, &limits, now))
            .collect(),
    ))
}

#[utoipa::path(post, path = "/api/v1/doorways", tag = "doorways", request_body = DoorwayInput,
    responses(
        (status = 201, description = "Doorway created", body = DoorwayWithStatus),
        (status = 400, description = "Invalid rooms or DevEUI", body = ErrorBody),
        (status = 409, description = "DevEUI of another doorway, or another doorway with the same \
            rooms and note", body = ErrorBody)))]
async fn create_doorway(
    State(pool): State<SqlitePool>,
    State(limits): State<Monitoring>,
    State(events): State<Events>,
    input: Result<Json<DoorwayInput>, JsonRejection>,
) -> ApiResult<(StatusCode, Json<DoorwayWithStatus>)> {
    let Json(input) = input?;
    let input = input.normalized().map_err(ApiError::bad_request)?;
    let doorway = db::create_doorway(&pool, &input)
        .await
        .map_err(doorway_error)?;
    events.changed();
    Ok((
        StatusCode::CREATED,
        Json(DoorwayWithStatus::new(doorway, &limits, crate::now())),
    ))
}

#[utoipa::path(put, path = "/api/v1/doorways/{id}", tag = "doorways", request_body = DoorwayInput,
    params(("id" = i64, Path, description = "Doorway id")),
    responses(
        (status = 200, description = "Doorway updated", body = DoorwayWithStatus),
        (status = 400, description = "Invalid rooms or DevEUI", body = ErrorBody),
        (status = 404, description = "Unknown doorway", body = ErrorBody),
        (status = 409, description = "Rooms of a doorway with passages, DevEUI of another \
            doorway, or another doorway with the same rooms and note", body = ErrorBody)))]
async fn update_doorway(
    State(pool): State<SqlitePool>,
    State(limits): State<Monitoring>,
    State(events): State<Events>,
    Path(id): Path<i64>,
    input: Result<Json<DoorwayInput>, JsonRejection>,
) -> ApiResult<Json<DoorwayWithStatus>> {
    let Json(input) = input?;
    let input = input.normalized().map_err(ApiError::bad_request)?;
    if let Some(doorway) = db::update_doorway(&pool, id, &input)
        .await
        .map_err(doorway_error)?
    {
        events.changed();
        return Ok(Json(DoorwayWithStatus::new(doorway, &limits, crate::now())));
    }
    match db::get_doorway(&pool, id).await? {
        None => Err(ApiError::not_found("unknown doorway")),
        Some(_) => Err(ApiError::conflict(
            "passages were counted through the doorway, so its rooms cannot be changed",
        )),
    }
}

#[utoipa::path(delete, path = "/api/v1/doorways/{id}", tag = "doorways",
    params(("id" = i64, Path, description = "Doorway id")),
    responses(
        (status = 204, description = "Doorway deleted"),
        (status = 404, description = "Unknown doorway", body = ErrorBody),
        (status = 409, description = "Doorway has passages", body = ErrorBody)))]
async fn delete_doorway(
    State(pool): State<SqlitePool>,
    State(events): State<Events>,
    Path(id): Path<i64>,
) -> ApiResult<StatusCode> {
    match db::delete_doorway(&pool, id).await {
        Ok(true) => {
            events.changed();
            Ok(StatusCode::NO_CONTENT)
        }
        Ok(false) => Err(ApiError::not_found("unknown doorway")),
        Err(e) if violation(&e) == Some(ErrorKind::ForeignKeyViolation) => {
            Err(ApiError::conflict("the doorway has passages"))
        }
        Err(e) => Err(e.into()),
    }
}

#[utoipa::path(get, path = "/api/v1/doorways/{id}/passages", tag = "doorways",
    params(("id" = i64, Path, description = "Doorway id"), PageQuery),
    responses(
        (status = 200, description = "A page of the doorway's passage intervals, and of its \
            reports with only blind zones, newest first: the 100 latest before the given time; \
            empty after the oldest", body = [Passage]),
        (status = 400, description = "Invalid time", body = ErrorBody),
        (status = 404, description = "Unknown doorway", body = ErrorBody)))]
async fn doorway_passages(
    State(pool): State<SqlitePool>,
    Path(id): Path<i64>,
    query: Result<Query<PageQuery>, QueryRejection>,
) -> ApiResult<Json<Vec<Passage>>> {
    let Query(PageQuery { before }) = query?;
    db::passage_page(&pool, id, before, PAGE_ROWS)
        .await?
        .map(Json)
        .ok_or_else(|| ApiError::not_found("unknown doorway"))
}

#[utoipa::path(get, path = "/api/v1/occupancy", tag = "occupancy",
    responses((status = 200, description = "Occupancy since local midnight", body = Occupancy)))]
async fn get_occupancy(
    State(pool): State<SqlitePool>,
    State(limits): State<Monitoring>,
) -> ApiResult<Json<Occupancy>> {
    Ok(Json(
        occupancy::compute(&pool, &limits, crate::now()).await?,
    ))
}

/// An interval of time.
#[derive(Debug, Deserialize, IntoParams)]
#[into_params(parameter_in = Query)]
struct IntervalQuery {
    /// Start, Unix time in seconds.
    start: i64,
    /// End, Unix time in seconds; at most 3660 days after the start.
    end: i64,
}

#[utoipa::path(get, path = "/api/v1/timeline", tag = "timeline", params(IntervalQuery),
    responses(
        (status = 200, description = "Occupancy of each room and the total, and entries into each \
            room, since local midnight; every point for up to 25 hours, otherwise the maximum per \
            bucket, and for more than 31 days per day", body = Timeline),
        (status = 400, description = "Invalid interval", body = ErrorBody)))]
async fn get_timeline(
    State(pool): State<SqlitePool>,
    query: Result<Query<IntervalQuery>, QueryRejection>,
) -> ApiResult<Json<Timeline>> {
    let Query(IntervalQuery { start, end }) = query?;
    if end <= start {
        return Err(ApiError::bad_request("the interval ends before it starts"));
    }
    if end - start > timelines::MAX_INTERVAL {
        return Err(ApiError::bad_request(format!(
            "the interval is longer than {} days",
            timelines::MAX_DAILY_DAYS
        )));
    }
    Ok(Json(
        timelines::timeline(&pool, start, end, crate::now()).await?,
    ))
}

/// How often an event stream without changes sends a `ping` event.
const PING_INTERVAL: std::time::Duration = std::time::Duration::from_secs(15);

/// Server-Sent Events: `changed` (the message's data) whenever a sensor report is stored or the
/// configuration is edited, after which the pages reload their data; a `code-used` event when an app
/// login code was used, after which a page showing one gets a new one; and a `ping` event every 15
/// seconds, by which a page notices a lost connection.
#[utoipa::path(get, path = "/api/v1/events", tag = "events",
    responses(
        (status = 200, description = "An endless stream of `changed` messages, \
            `code-used` events, and `ping` events every 15 seconds",
            content_type = "text/event-stream", body = String),
        (status = 429, description = "Too many streams open in this session", body = ErrorBody)))]
async fn events(
    State(events): State<Events>,
    Extension(session): Extension<auth::Session>,
) -> ApiResult<Sse<impl Stream<Item = Result<Event, Infallible>>>> {
    let stream = events.stream(session.token).ok_or_else(|| {
        ApiError::new(
            StatusCode::TOO_MANY_REQUESTS,
            "too many live update streams open",
        )
    })?;
    let ping = KeepAlive::new()
        .interval(PING_INTERVAL)
        // Browsers dispatch no event without data.
        .event(Event::default().event("ping").data("ping"));
    Ok(Sse::new(stream).keep_alive(ping))
}

async fn openapi() -> Json<utoipa::openapi::OpenApi> {
    Json(ApiDoc::openapi())
}

/// The process is running.
async fn livez() -> &'static str {
    "ok"
}

/// The database is open and migrated.
async fn readyz(State(pool): State<SqlitePool>) -> (StatusCode, &'static str) {
    match sqlx::query("SELECT 1").execute(&pool).await {
        Ok(_) => (StatusCode::OK, "ok"),
        Err(_) => (StatusCode::SERVICE_UNAVAILABLE, "database unavailable"),
    }
}
