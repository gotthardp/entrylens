// SPDX-License-Identifier: MPL-2.0

//! The client's address, and the middleware that checks each request.

use std::convert::Infallible;
use std::fmt;
use std::net::{IpAddr, SocketAddr};

use axum::extract::{ConnectInfo, FromRequestParts, OriginalUri, Request, State};
use axum::http::request::Parts;
use axum::http::{Method, StatusCode, header};
use axum::middleware::Next;
use axum::response::{IntoResponse, Response};

use super::Role;
use super::sessions::{cookie_token, session};
use crate::AppState;
use crate::error::ApiError;

/// The client's address: the connection's, or behind the trusted reverse proxy the last address
/// in its `X-Forwarded-For` (the one the proxy added); `None` if unknown (in tests).
#[derive(Debug, Clone, Copy)]
pub struct ClientIp(pub Option<IpAddr>);

impl fmt::Display for ClientIp {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self.0 {
            Some(ip) => write!(f, "{ip}"),
            None => f.write_str("unknown address"),
        }
    }
}

impl FromRequestParts<AppState> for ClientIp {
    type Rejection = Infallible;

    async fn from_request_parts(parts: &mut Parts, state: &AppState) -> Result<Self, Infallible> {
        // Through the extractor, which also takes `MockConnectInfo` in tests.
        let peer = ConnectInfo::<SocketAddr>::from_request_parts(parts, state)
            .await
            .ok()
            .map(|c| c.0.ip());
        let forwarded = || {
            parts
                .headers
                .get_all("x-forwarded-for")
                .iter()
                .filter_map(|v| v.to_str().ok())
                .flat_map(|v| v.split(','))
                .next_back()
                .and_then(|ip| ip.trim().parse().ok())
        };
        Ok(match (peer, state.http.trusted_proxy) {
            (Some(peer), Some(proxy)) if peer == proxy => ClientIp(forwarded().or(Some(peer))),
            _ => ClientIp(peer),
        })
    }
}

/// Lets a request with a session through, with the [`Session`](super::Session) in its extensions;
/// 401 without.
pub async fn require_user(State(state): State<AppState>, request: Request, next: Next) -> Response {
    guard(&state, request, next, Role::Viewer).await
}

/// Lets an administrator's request through, with the [`Session`](super::Session) in its extensions;
/// 401 without a session, 403 for a viewer.
pub async fn require_admin(
    State(state): State<AppState>,
    request: Request,
    next: Next,
) -> Response {
    guard(&state, request, next, Role::Admin).await
}

async fn guard(state: &AppState, mut request: Request, next: Next, needed: Role) -> Response {
    let found = match cookie_token(request.headers(), &state.http) {
        Some(token) => session(&state.pool, token, &state.http, crate::now()).await,
        None => Ok(None),
    };
    match found {
        Err(e) => ApiError::from(e).into_response(),
        Ok(None) => ApiError::new(StatusCode::UNAUTHORIZED, "login needed").into_response(),
        Ok(Some(s)) if needed == Role::Admin && s.user.role != Role::Admin => {
            ApiError::new(StatusCode::FORBIDDEN, "only for administrators").into_response()
        }
        Ok(Some(s)) => {
            request.extensions_mut().insert(s);
            next.run(request).await
        }
    }
}

/// Refuses a request other than `GET` or `HEAD` from another site: its `Origin` must name the
/// host the request was sent to. Browsers send `Origin` with every such request; the cookie's
/// SameSite=Strict already keeps them from sending the session, so this is a second line.
pub async fn same_origin(request: Request, next: Next) -> Response {
    if matches!(*request.method(), Method::GET | Method::HEAD) {
        return next.run(request).await;
    }
    let headers = request.headers();
    let host = headers
        .get(header::HOST)
        .and_then(|v| v.to_str().ok())
        .or_else(|| request.uri().authority().map(|a| a.as_str()));
    let origin = headers.get(header::ORIGIN).and_then(|v| v.to_str().ok());
    let same = match (host, origin) {
        (Some(host), Some(origin)) => origin
            .split_once("://")
            .is_some_and(|(_, authority)| authority.eq_ignore_ascii_case(host)),
        _ => false,
    };
    if !same {
        // The full path: within the nested API router, the URI lacks its prefix.
        let uri = request
            .extensions()
            .get::<OriginalUri>()
            .map_or(request.uri(), |u| &u.0);
        tracing::warn!(
            "{} {} refused: origin {origin:?} is not host {host:?}",
            request.method(),
            uri.path()
        );
        return ApiError::new(StatusCode::FORBIDDEN, "a request from another site").into_response();
    }
    next.run(request).await
}
