// SPDX-License-Identifier: MPL-2.0

//! API integration tests against an in-memory database.

use std::net::SocketAddr;
use std::sync::{Arc, Mutex};
use std::time::Duration;

use axum::Router;
use axum::body::{Body, BodyDataStream};
use axum::extract::connect_info::MockConnectInfo;
use axum::http::{HeaderMap, HeaderValue, Method, Request, StatusCode, header};
use entrylens::AppState;
use entrylens::auth::{self, Role};
use entrylens::config::{Chirpstack, Http, Monitoring};
use entrylens::events::Events;
use futures_util::StreamExt;
use serde_json::{Value, json};
use sqlx::SqlitePool;
use tower::ServiceExt;
use tower_http::set_header::SetRequestHeaderLayer;
use utoipa::OpenApi;

/// The password of the test users.
const PASSWORD: &str = "a test password";

/// The application, logged in as an administrator as a browser uses it (see [`browser`]), and
/// its database.
async fn setup() -> (Router, SqlitePool) {
    let pool = entrylens::db::connect_in_memory().await.unwrap();
    let app = app_of(state(&pool));
    let cookie = login_as(&app, &pool, "admin", Role::Admin).await;
    (browser(app, &cookie), pool)
}

fn state(pool: &SqlitePool) -> AppState {
    AppState {
        pool: pool.clone(),
        monitoring: Monitoring::default(),
        chirpstack: chirpstack(),
        events: Events::default(),
        http: Http::default(),
        throttle: Default::default(),
    }
}

fn app_of(state: AppState) -> Router {
    entrylens::app(state, "Nasi Nemci")
}

fn chirpstack() -> Chirpstack {
    Chirpstack {
        token: Some("secret".to_owned()),
        allow: Vec::new(),
    }
}

/// The site's host and origin, as a browser sends them.
const HOST: &str = "entrylens.test";
const ORIGIN: &str = "https://entrylens.test";

/// The application as a browser uses it: with the session `cookie` ("name=token"), and the
/// site's host and origin.
fn browser(app: Router, cookie: &str) -> Router {
    let header = |name, value: &str| {
        SetRequestHeaderLayer::if_not_present(name, HeaderValue::from_str(value).unwrap())
    };
    app.layer(header(header::COOKIE, cookie))
        .layer(header(header::HOST, HOST))
        .layer(header(header::ORIGIN, ORIGIN))
}

/// A request with the given headers: its status, headers and body.
async fn send(
    app: &Router,
    method: Method,
    uri: &str,
    headers: &[(&str, &str)],
    body: Option<Value>,
) -> (StatusCode, HeaderMap, Value) {
    let mut request = Request::builder().method(method).uri(uri);
    for (name, value) in headers {
        request = request.header(*name, *value);
    }
    let request = match body {
        Some(body) => request
            .header("content-type", "application/json")
            .body(Body::from(body.to_string())),
        None => request.body(Body::empty()),
    };
    let response = app.clone().oneshot(request.unwrap()).await.unwrap();
    let (status, headers) = (response.status(), response.headers().clone());
    let bytes = axum::body::to_bytes(response.into_body(), usize::MAX)
        .await
        .unwrap();
    (
        status,
        headers,
        serde_json::from_slice(&bytes).unwrap_or(Value::Null),
    )
}

/// A login from the site: its status, `Set-Cookie` and body.
async fn login(app: &Router, name: &str, password: &str) -> (StatusCode, String, Value) {
    let body = json!({ "name": name, "password": password });
    let site = [("host", HOST), ("origin", ORIGIN)];
    let (status, headers, body) = send(app, Method::POST, "/api/v1/login", &site, Some(body)).await;
    let cookie = headers
        .get(header::SET_COOKIE)
        .map_or("", |v| v.to_str().unwrap())
        .to_owned();
    (status, cookie, body)
}

/// Adds the user `name` and logs them in; their session cookie, as "name=token".
async fn login_as(app: &Router, pool: &SqlitePool, name: &str, role: Role) -> String {
    auth::add_user(pool, name, PASSWORD, role).await.unwrap();
    let (status, cookie, _) = login(app, name, PASSWORD).await;
    assert_eq!(status, StatusCode::OK);
    cookie.split(';').next().unwrap().to_owned()
}

/// The status of a request, without reading its body (an event stream's never ends).
async fn status(app: &Router, method: Method, uri: &str) -> StatusCode {
    let request = Request::builder().method(method).uri(uri);
    let request = request
        .header("content-type", "application/json")
        .body(Body::from("{}"))
        .unwrap();
    app.clone().oneshot(request).await.unwrap().status()
}

async fn call(app: &Router, method: Method, uri: &str, body: Option<Value>) -> (StatusCode, Value) {
    let request = Request::builder().method(method).uri(uri);
    let request = match body {
        Some(body) => request
            .header("content-type", "application/json")
            .body(Body::from(body.to_string())),
        None => request.body(Body::empty()),
    };
    let response = app.clone().oneshot(request.unwrap()).await.unwrap();
    let status = response.status();
    let bytes = axum::body::to_bytes(response.into_body(), usize::MAX)
        .await
        .unwrap();
    let value = serde_json::from_slice(&bytes).unwrap_or(Value::Null);
    (status, value)
}

/// A GET of `uri`: the status, the content type and caching headers, and the body as text.
async fn get(app: &Router, uri: &str) -> (StatusCode, String, String, String) {
    let request = Request::builder().uri(uri).body(Body::empty()).unwrap();
    let response = app.clone().oneshot(request).await.unwrap();
    let header = |name| {
        response
            .headers()
            .get(name)
            .map_or("", |v| v.to_str().unwrap())
            .to_owned()
    };
    let (content_type, cache) = (header("content-type"), header("cache-control"));
    let status = response.status();
    let bytes = axum::body::to_bytes(response.into_body(), usize::MAX)
        .await
        .unwrap();
    (
        status,
        content_type,
        cache,
        String::from_utf8_lossy(&bytes).into(),
    )
}

async fn create_room(app: &Router, name: &str) -> i64 {
    let (status, room) = call(
        app,
        Method::POST,
        "/api/v1/rooms",
        Some(json!({ "name": name })),
    )
    .await;
    assert_eq!(status, StatusCode::CREATED);
    room["id"].as_i64().unwrap()
}

async fn create_doorway(app: &Router, inside: i64, outside: Option<i64>) -> i64 {
    create_noted_doorway(app, inside, outside, None).await
}

/// Doorways connecting the same rooms need different notes.
async fn create_noted_doorway(
    app: &Router,
    inside: i64,
    outside: Option<i64>,
    note: Option<&str>,
) -> i64 {
    let body = json!({ "inside_room": inside, "outside_room": outside, "note": note });
    let (status, doorway) = call(app, Method::POST, "/api/v1/doorways", Some(body)).await;
    assert_eq!(status, StatusCode::CREATED);
    doorway["id"].as_i64().unwrap()
}

/// Every path of the OpenAPI document is for administrators, unless it is public or for
/// viewers: so a new route that is not put among those cannot be used by others.
#[tokio::test]
async fn access_is_denied_by_default() {
    let pool = entrylens::db::connect_in_memory().await.unwrap();
    let app = app_of(state(&pool));
    let admin = browser(
        app.clone(),
        &login_as(&app, &pool, "admin", Role::Admin).await,
    );
    let viewer = browser(
        app.clone(),
        &login_as(&app, &pool, "kasa", Role::Viewer).await,
    );
    let anonymous = browser(app.clone(), "");
    let public = ["/api/v1/login", "/api/v1/login/code", "/api/v1/chirpstack"];
    let for_viewers = [
        "/api/v1/session",
        "/api/v1/logout",
        "/api/v1/occupancy",
        "/api/v1/timeline",
        "/api/v1/events",
    ];

    let doc = serde_json::to_value(entrylens::api::ApiDoc::openapi()).unwrap();
    let paths = doc["paths"].as_object().unwrap();
    assert!(paths.len() >= 13, "all paths are listed");
    for (path, operations) in paths {
        let uri = path.replace("{id}", "1");
        for method in operations.as_object().unwrap().keys() {
            let method: Method = method.to_uppercase().parse().unwrap();
            let what = format!("{method} {path}");
            if public.contains(&path.as_str()) {
                continue;
            }
            assert_eq!(
                status(&anonymous, method.clone(), &uri).await,
                StatusCode::UNAUTHORIZED,
                "{what}"
            );
            // Logging out would end the session; it is tested by itself.
            if path == "/api/v1/logout" {
                continue;
            }
            let as_viewer = status(&viewer, method.clone(), &uri).await;
            if for_viewers.contains(&path.as_str()) {
                assert!(
                    ![StatusCode::UNAUTHORIZED, StatusCode::FORBIDDEN].contains(&as_viewer),
                    "{what}"
                );
            } else {
                assert_eq!(as_viewer, StatusCode::FORBIDDEN, "{what}");
            }
            let as_admin = status(&admin, method.clone(), &uri).await;
            assert!(
                ![StatusCode::UNAUTHORIZED, StatusCode::FORBIDDEN].contains(&as_admin),
                "{what}"
            );
        }
    }
    // The OpenAPI document itself is for administrators.
    assert_eq!(
        status(&anonymous, Method::GET, "/api/openapi.json").await,
        StatusCode::UNAUTHORIZED
    );
    assert_eq!(
        status(&viewer, Method::GET, "/api/openapi.json").await,
        StatusCode::FORBIDDEN
    );
    assert_eq!(
        status(&admin, Method::GET, "/api/openapi.json").await,
        StatusCode::OK
    );
    // The health endpoints and the frontend's files are public.
    assert_eq!(
        status(&anonymous, Method::GET, "/livez").await,
        StatusCode::OK
    );
    assert_eq!(
        status(&anonymous, Method::GET, "/readyz").await,
        StatusCode::OK
    );
}

#[tokio::test]
async fn users_log_in_and_out() {
    let pool = entrylens::db::connect_in_memory().await.unwrap();
    let app = app_of(state(&pool));
    auth::add_user(&pool, "Kasa", PASSWORD, Role::Viewer)
        .await
        .unwrap();

    // A wrong password and an unknown name get the same answer.
    let (status_wrong, cookie, wrong) = login(&app, "kasa", "a wrong password").await;
    let (status_unknown, _, unknown) = login(&app, "nobody", PASSWORD).await;
    assert_eq!(status_wrong, StatusCode::UNAUTHORIZED);
    assert_eq!((status_unknown, &unknown), (status_wrong, &wrong));
    assert_eq!(cookie, "");

    // The name is not case-sensitive; the cookie is for this site's scripts-free use only.
    let (status, cookie, body) = login(&app, " kasa ", PASSWORD).await;
    assert_eq!(status, StatusCode::OK);
    assert_eq!(
        body,
        json!({ "name": "Kasa", "role": "viewer", "version": env!("CARGO_PKG_VERSION") })
    );
    let (pair, attributes) = cookie.split_once(';').unwrap();
    let token = pair.strip_prefix("__Host-entrylens=").unwrap();
    assert_eq!(token.len(), 43, "256 bits in base64url");
    assert_eq!(
        attributes,
        " Path=/; HttpOnly; SameSite=Strict; Max-Age=7776000; Secure"
    );
    // Only the token's hash is stored.
    let stored: Vec<u8> = sqlx::query_scalar("SELECT token FROM sessions")
        .fetch_one(&pool)
        .await
        .unwrap();
    assert_ne!(stored, token.as_bytes());

    let user = browser(app.clone(), pair);
    let (status, session) = call(&user, Method::GET, "/api/v1/session", None).await;
    assert_eq!(status, StatusCode::OK);
    assert_eq!(session["name"], "Kasa");
    // A made-up token is no session.
    let forged = browser(app.clone(), &format!("__Host-entrylens={}", "A".repeat(43)));
    let (status, _) = call(&forged, Method::GET, "/api/v1/session", None).await;
    assert_eq!(status, StatusCode::UNAUTHORIZED);

    // Logging out ends the session and removes the cookie.
    let site = [("host", HOST), ("origin", ORIGIN), ("cookie", pair)];
    let (status, headers, _) = send(&app, Method::POST, "/api/v1/logout", &site, None).await;
    assert_eq!(status, StatusCode::NO_CONTENT);
    assert!(
        headers[header::SET_COOKIE]
            .to_str()
            .unwrap()
            .starts_with("__Host-entrylens=; ")
    );
    let (status, _) = call(&user, Method::GET, "/api/v1/session", None).await;
    assert_eq!(status, StatusCode::UNAUTHORIZED);

    // A session ends when unused for 14 days, or after 90 days.
    for (column, days) in [("last_used", 14), ("created", 90)] {
        let (_, cookie, _) = login(&app, "kasa", PASSWORD).await;
        let user = browser(app.clone(), cookie.split(';').next().unwrap());
        assert_eq!(
            call(&user, Method::GET, "/api/v1/session", None).await.0,
            StatusCode::OK
        );
        sqlx::query(&format!(
            "UPDATE sessions SET {column} = {column} - ? * 86400"
        ))
        .bind(days)
        .execute(&pool)
        .await
        .unwrap();
        let (status, _) = call(&user, Method::GET, "/api/v1/session", None).await;
        assert_eq!(status, StatusCode::UNAUTHORIZED, "{column}");
    }

    // A new password, or removing the user, ends their sessions.
    for change in ["password", "removal"] {
        let (_, cookie, _) = login(&app, "kasa", PASSWORD).await;
        let user = browser(app.clone(), cookie.split(';').next().unwrap());
        match change {
            "password" => auth::set_password(&pool, "kasa", PASSWORD).await.unwrap(),
            _ => auth::remove_user(&pool, "kasa").await.unwrap(),
        }
        let (status, _) = call(&user, Method::GET, "/api/v1/session", None).await;
        assert_eq!(status, StatusCode::UNAUTHORIZED, "{change}");
    }
    assert!(auth::list_users(&pool).await.unwrap().is_empty());
}

/// An administrator's one-time code logs in the Android app, once and only while it is valid.
#[tokio::test]
async fn app_logs_in_with_a_code() {
    let pool = entrylens::db::connect_in_memory().await.unwrap();
    let app = app_of(state(&pool));
    let admin = browser(
        app.clone(),
        &login_as(&app, &pool, "admin", Role::Admin).await,
    );
    let new_code = || async {
        let (status, body) = call(&admin, Method::POST, "/api/v1/app-code", None).await;
        assert_eq!(status, StatusCode::CREATED);
        assert_eq!(body["valid_seconds"], 120);
        body["code"].as_str().unwrap().to_owned()
    };
    let use_code = |code: String| {
        let app = app.clone();
        async move {
            let site = [("host", HOST), ("origin", ORIGIN)];
            let body = Some(json!({ "code": code }));
            send(&app, Method::POST, "/api/v1/login/code", &site, body).await
        }
    };

    // Only the code's hash is stored.
    let first = new_code().await;
    assert_eq!(first.len(), 43, "256 bits in base64url");
    let stored: Vec<u8> = sqlx::query_scalar("SELECT code FROM login_codes")
        .fetch_one(&pool)
        .await
        .unwrap();
    assert_ne!(stored, first.as_bytes());

    // The page's next code leaves the first one valid; each gives a session of its own.
    let second = new_code().await;
    for code in [&first, &second] {
        let (status, headers, body) = use_code(code.clone()).await;
        assert_eq!(status, StatusCode::OK);
        assert_eq!(body["name"], "admin");
        assert_eq!(body["role"], "admin");
        let cookie = headers[header::SET_COOKIE].to_str().unwrap();
        let phone = browser(app.clone(), cookie.split(';').next().unwrap());
        let (status, _) = call(&phone, Method::GET, "/api/v1/doorways", None).await;
        assert_eq!(status, StatusCode::OK);
        // Logging out the phone leaves the page logged in.
        let (status, _) = call(&phone, Method::POST, "/api/v1/logout", None).await;
        assert_eq!(status, StatusCode::NO_CONTENT);
    }

    // A used, unknown or expired code gets the same answer, and no cookie.
    let expired = new_code().await;
    sqlx::query("UPDATE login_codes SET expires = expires - 120")
        .execute(&pool)
        .await
        .unwrap();
    for code in [first, "unknown".to_owned(), expired] {
        let (status, headers, body) = use_code(code).await;
        assert_eq!(status, StatusCode::UNAUTHORIZED);
        assert_eq!(body["error"], "the code was already used or has expired");
        assert!(headers.get(header::SET_COOKIE).is_none());
    }
    // The next code deletes the expired one.
    new_code().await;
    let codes = || async {
        sqlx::query_scalar::<_, i64>("SELECT COUNT(*) FROM login_codes")
            .fetch_one(&pool)
            .await
            .unwrap()
    };
    assert_eq!(codes().await, 1);

    // A new password, or removing the user, deletes the codes.
    auth::set_password(&pool, "admin", PASSWORD).await.unwrap();
    assert_eq!(codes().await, 0);
    let (_, cookie, _) = login(&app, "admin", PASSWORD).await;
    let admin = browser(app.clone(), cookie.split(';').next().unwrap());
    let (status, _) = call(&admin, Method::POST, "/api/v1/app-code", None).await;
    assert_eq!(status, StatusCode::CREATED);
    assert_eq!(codes().await, 1);
    auth::remove_user(&pool, "admin").await.unwrap();
    assert_eq!(codes().await, 0);
}

/// A page that stays open keeps its login: its checks of the session renew it while its live
/// update stream is open; other checks do not.
#[tokio::test]
async fn open_pages_keep_their_login() {
    let pool = entrylens::db::connect_in_memory().await.unwrap();
    let app = app_of(state(&pool));
    let cookie = login_as(&app, &pool, "wall", Role::Viewer).await;
    let app = browser(app, &cookie);
    let age = || async {
        sqlx::query_scalar::<_, i64>("SELECT unixepoch() - created FROM sessions")
            .fetch_one(&pool)
            .await
            .unwrap()
    };
    let older = || async {
        sqlx::query("UPDATE sessions SET created = created - 89 * 86400")
            .execute(&pool)
            .await
            .unwrap()
    };
    // Without a page open: no renewal.
    older().await;
    let (status, headers, _) = send(&app, Method::GET, "/api/v1/session", &[], None).await;
    assert_eq!(status, StatusCode::OK);
    assert!(headers.get(header::SET_COOKIE).is_none());
    assert!(age().await >= 89 * 86400);

    // With the page's stream open: renewed, with the cookie.
    let request = Request::builder().uri("/api/v1/events").body(Body::empty());
    let stream = app.clone().oneshot(request.unwrap()).await.unwrap();
    assert_eq!(stream.status(), StatusCode::OK);
    let (status, headers, _) = send(&app, Method::GET, "/api/v1/session", &[], None).await;
    assert_eq!(status, StatusCode::OK);
    let renewed = headers[header::SET_COOKIE].to_str().unwrap();
    assert!(renewed.starts_with(&format!("{cookie};")), "{renewed}");
    assert!(renewed.contains("Max-Age=7776000"), "{renewed}");
    assert!(age().await < 60);
    drop(stream);
}

/// The development users log in with their names as passwords, and are recognised as such.
#[tokio::test]
async fn development_users_are_recognised() {
    let pool = entrylens::db::connect_in_memory().await.unwrap();
    let file = concat!(env!("CARGO_MANIFEST_DIR"), "/dev-users.sql");
    sqlx::raw_sql(&std::fs::read_to_string(file).unwrap())
        .execute(&pool)
        .await
        .unwrap();
    auth::add_user(&pool, "kasa", PASSWORD, Role::Viewer)
        .await
        .unwrap();
    let app = app_of(state(&pool));
    for (name, role) in [("admin", "admin"), ("viewer", "viewer")] {
        let (status, _, body) = login(&app, name, name).await;
        assert_eq!(
            (status, body["role"].as_str()),
            (StatusCode::OK, Some(role))
        );
    }
    let weak = auth::users_with_name_as_password(&pool).await.unwrap();
    assert_eq!(weak, ["admin", "viewer"]);
}

#[tokio::test]
async fn failed_logins_are_throttled() {
    let pool = entrylens::db::connect_in_memory().await.unwrap();
    let app = app_of(state(&pool));
    auth::add_user(&pool, "admin", PASSWORD, Role::Admin)
        .await
        .unwrap();
    for _ in 0..5 {
        let (status, _, _) = login(&app, "admin", "a wrong password").await;
        assert_eq!(status, StatusCode::UNAUTHORIZED);
    }
    // Locked out, even with the right password.
    let body = json!({ "name": "admin", "password": PASSWORD });
    let site = [("host", HOST), ("origin", ORIGIN)];
    let (status, headers, body) =
        send(&app, Method::POST, "/api/v1/login", &site, Some(body)).await;
    assert_eq!(status, StatusCode::TOO_MANY_REQUESTS);
    // 15 seconds, or 14 if the clock ticked meanwhile.
    let retry: i64 = headers[header::RETRY_AFTER]
        .to_str()
        .unwrap()
        .parse()
        .unwrap();
    assert!((14..=15).contains(&retry), "{retry}");
    assert!(body["error"].is_string());
}

/// A name that no user can have is not remembered: it is refused, but never throttled.
#[tokio::test]
async fn invalid_login_names_are_refused() {
    let pool = entrylens::db::connect_in_memory().await.unwrap();
    let app = app_of(state(&pool));
    for name in ["a".repeat(51), " ".to_owned()] {
        for _ in 0..8 {
            let (status, _, body) = login(&app, &name, PASSWORD).await;
            assert_eq!(status, StatusCode::UNAUTHORIZED);
            assert_eq!(body["error"], "wrong name or password");
        }
    }
}

#[tokio::test]
async fn simultaneous_logins_are_throttled() {
    let pool = entrylens::db::connect_in_memory().await.unwrap();
    let app = app_of(state(&pool));
    let logins = (0..12).map(|_| login(&app, "admin", "a wrong password"));
    let answers = futures_util::future::join_all(logins).await;
    let count = |status| answers.iter().filter(|a| a.0 == status).count();
    assert_eq!(count(StatusCode::UNAUTHORIZED), 5);
    assert_eq!(count(StatusCode::TOO_MANY_REQUESTS), 7);
}

#[tokio::test]
async fn logins_given_up_are_throttled() {
    // A file, as a query given up closes the connection, and with it a database in memory.
    let path = std::env::temp_dir().join(format!("entrylens-logins-{}.db", std::process::id()));
    let pool = entrylens::db::connect(&path).await.unwrap();
    let state = state(&pool);
    let app = app_of(state.clone());
    for _ in 0..5 {
        // The client disconnects at once; the attempt counts, and its check blocks the next one.
        let given_up = login(&app, "admin", "a wrong password");
        let _ = tokio::time::timeout(Duration::ZERO, given_up).await;
        drop(state.throttle.turn().await);
    }
    let (status, _, _) = login(&app, "admin", "a wrong password").await;
    pool.close().await;
    for suffix in ["", "-wal", "-shm"] {
        let _ = std::fs::remove_file(format!("{}{suffix}", path.display()));
    }
    assert_eq!(status, StatusCode::TOO_MANY_REQUESTS);
}

#[tokio::test]
async fn requests_from_other_sites_are_refused() {
    let pool = entrylens::db::connect_in_memory().await.unwrap();
    let app = app_of(state(&pool));
    let cookie = login_as(&app, &pool, "admin", Role::Admin).await;
    let body = || Some(json!({ "name": "A" }));
    // Another origin, or none: refused before any change.
    for origin in [vec![("origin", "https://attacker.example")], vec![]] {
        let mut headers = vec![("host", HOST), ("cookie", cookie.as_str())];
        headers.extend(origin);
        let (status, _, _) = send(&app, Method::POST, "/api/v1/rooms", &headers, body()).await;
        assert_eq!(status, StatusCode::FORBIDDEN);
    }
    let admin = browser(app.clone(), &cookie);
    let (status, rooms) = call(&admin, Method::GET, "/api/v1/rooms", None).await;
    assert_eq!((status, rooms), (StatusCode::OK, json!([])));
    // A login too.
    let body = json!({ "name": "admin", "password": PASSWORD });
    let headers = [("host", HOST), ("origin", "http://attacker.example")];
    let (status, _, _) = send(&app, Method::POST, "/api/v1/login", &headers, Some(body)).await;
    assert_eq!(status, StatusCode::FORBIDDEN);
}

#[tokio::test]
async fn chirpstack_addresses_are_checked_behind_the_proxy() {
    let pool = entrylens::db::connect_in_memory().await.unwrap();
    let mut state = state(&pool);
    state.chirpstack.allow = vec!["10.0.0.5".parse().unwrap()];
    state.http.trusted_proxy = Some("127.0.0.1".parse().unwrap());
    let from = |peer: &str| {
        app_of(state.clone()).layer(MockConnectInfo(peer.parse::<SocketAddr>().unwrap()))
    };
    let event = |app: Router, forwarded: &'static str| async move {
        let mut headers = vec![("authorization", "Bearer secret")];
        if !forwarded.is_empty() {
            headers.push(("x-forwarded-for", forwarded));
        }
        let uri = "/api/v1/chirpstack?event=status";
        send(&app, Method::POST, uri, &headers, Some(json!({})))
            .await
            .0
    };
    // Directly from the allowed address; through the proxy, by the address it added last.
    assert_eq!(
        event(from("10.0.0.5:4000"), "").await,
        StatusCode::NO_CONTENT
    );
    assert_eq!(
        event(from("127.0.0.1:4000"), "203.0.113.9, 10.0.0.5").await,
        StatusCode::NO_CONTENT
    );
    // Not from another address, nor through the proxy for it, nor by a header from elsewhere.
    assert_eq!(
        event(from("10.0.0.6:4000"), "").await,
        StatusCode::FORBIDDEN
    );
    assert_eq!(
        event(from("127.0.0.1:4000"), "10.0.0.5, 10.0.0.6").await,
        StatusCode::FORBIDDEN
    );
    assert_eq!(
        event(from("10.0.0.6:4000"), "10.0.0.5").await,
        StatusCode::FORBIDDEN
    );
}

#[tokio::test]
async fn responses_have_security_headers() {
    let (app, _) = setup().await;
    let (_, headers, _) = send(&app, Method::GET, "/api/v1/rooms", &[], None).await;
    let csp = headers[header::CONTENT_SECURITY_POLICY].to_str().unwrap();
    assert!(csp.starts_with("default-src 'self'") && csp.contains("frame-ancestors 'none'"));
    assert_eq!(headers[header::X_CONTENT_TYPE_OPTIONS], "nosniff");
    assert_eq!(headers[header::REFERRER_POLICY], "no-referrer");
    assert_eq!(
        headers[header::STRICT_TRANSPORT_SECURITY],
        "max-age=31536000"
    );
}

#[tokio::test]
async fn rooms_are_created_listed_renamed_and_deleted() {
    let (app, _) = setup().await;
    let b = create_room(&app, "  B ").await;
    let a = create_room(&app, "A").await;

    let (status, rooms) = call(&app, Method::GET, "/api/v1/rooms", None).await;
    assert_eq!(status, StatusCode::OK);
    assert_eq!(
        rooms,
        json!([
            { "id": a, "name": "A", "threshold": null },
            { "id": b, "name": "B", "threshold": null }
        ])
    );

    let uri = format!("/api/v1/rooms/{b}");
    let body = json!({ "name": "C", "threshold": 20 });
    let (status, room) = call(&app, Method::PUT, &uri, Some(body)).await;
    assert_eq!(status, StatusCode::OK);
    assert_eq!(room, json!({ "id": b, "name": "C", "threshold": 20 }));

    let (status, _) = call(&app, Method::DELETE, &uri, None).await;
    assert_eq!(status, StatusCode::NO_CONTENT);
    let (status, _) = call(&app, Method::DELETE, &uri, None).await;
    assert_eq!(status, StatusCode::NOT_FOUND);
}

#[tokio::test]
async fn invalid_room_names_are_rejected() {
    let (app, _) = setup().await;
    create_room(&app, "Hall").await;
    for (name, expected) in [
        ("hall", StatusCode::CONFLICT),
        ("   ", StatusCode::BAD_REQUEST),
        (&"x".repeat(101), StatusCode::BAD_REQUEST),
    ] {
        let (status, body) = call(
            &app,
            Method::POST,
            "/api/v1/rooms",
            Some(json!({ "name": name })),
        )
        .await;
        assert_eq!(status, expected, "{name}");
        assert!(body["error"].is_string());
    }
    let (status, _) = call(&app, Method::POST, "/api/v1/rooms", Some(json!({ "x": 1 }))).await;
    assert_eq!(status, StatusCode::BAD_REQUEST);
    let body = json!({ "name": "X", "threshold": 0 });
    let (status, body) = call(&app, Method::POST, "/api/v1/rooms", Some(body)).await;
    assert_eq!(status, StatusCode::BAD_REQUEST);
    assert_eq!(body["error"], "occupancy threshold must be at least 1");
    let (status, _) = call(
        &app,
        Method::PUT,
        "/api/v1/rooms/99",
        Some(json!({ "name": "X" })),
    )
    .await;
    assert_eq!(status, StatusCode::NOT_FOUND);
}

#[tokio::test]
async fn doorways_are_validated_and_protect_their_rooms() {
    let (app, pool) = setup().await;
    let a = create_room(&app, "A").await;
    let b = create_room(&app, "B").await;
    let ab = create_doorway(&app, b, Some(a)).await;
    let to_a = create_doorway(&app, a, None).await;

    // Without any sensor report or passage yet.
    let status = json!({
        "has_passages": false, "fault": 0, "view_code": 0, "voltage_mv": null, "last_report": null,
        "firmware": null, "last_passage": null, "dev_addr": null, "f_cnt": null, "inbound_total": null,
        "outbound_total": null, "no_passage": true, "no_report": true, "low_voltage": false,
        "outdated_firmware": false
    });
    let doorway = |id: i64, inside: i64, outside: Option<i64>| {
        let mut d = json!({
            "id": id, "dev_eui": null, "inside_room": inside, "outside_room": outside, "note": null
        });
        d.as_object_mut()
            .unwrap()
            .extend(status.as_object().unwrap().clone());
        d
    };
    let (_, doorways) = call(&app, Method::GET, "/api/v1/doorways", None).await;
    assert_eq!(
        doorways,
        json!([doorway(to_a, a, None), doorway(ab, b, Some(a))])
    );

    for body in [
        json!({ "inside_room": a, "outside_room": a }),
        json!({ "inside_room": 99, "outside_room": null }),
    ] {
        let (status, _) = call(&app, Method::POST, "/api/v1/doorways", Some(body)).await;
        assert_eq!(status, StatusCode::BAD_REQUEST);
    }

    // The DevEUI: normalized, unique, and removed again with an empty one.
    let uri = format!("/api/v1/doorways/{to_a}");
    let body =
        json!({ "dev_eui": "ac-1f-09-ff-fe-0a-00-01", "inside_room": a, "outside_room": null });
    let (status, doorway) = call(&app, Method::PUT, &uri, Some(body)).await;
    assert_eq!(status, StatusCode::OK);
    assert_eq!(doorway["dev_eui"], "AC1F09FFFE0A0001");
    for (dev_eui, expected) in [
        ("AC1F09FFFE0A0001", StatusCode::CONFLICT),
        ("AC1F09FFFE0A00", StatusCode::BAD_REQUEST),
        ("AC1F09FFFE0A000G", StatusCode::BAD_REQUEST),
    ] {
        let body = json!({ "dev_eui": dev_eui, "inside_room": b, "outside_room": a });
        let (status, body) = call(
            &app,
            Method::PUT,
            &format!("/api/v1/doorways/{ab}"),
            Some(body),
        )
        .await;
        assert_eq!(status, expected, "{dev_eui}");
        assert!(body["error"].is_string());
    }
    // The same DevEUI keeps the sensor's status, another one clears it.
    sqlx::query("UPDATE doorways SET firmware = '1.0.0' WHERE id = ?")
        .bind(to_a)
        .execute(&pool)
        .await
        .unwrap();
    let body = json!({ "dev_eui": "AC1F09FFFE0A0001", "inside_room": a, "outside_room": null });
    let (_, doorway) = call(&app, Method::PUT, &uri, Some(body)).await;
    assert_eq!(doorway["firmware"], "1.0.0");
    let body = json!({ "dev_eui": "", "inside_room": a, "outside_room": null });
    let (_, doorway) = call(&app, Method::PUT, &uri, Some(body)).await;
    assert_eq!(doorway["dev_eui"], Value::Null);
    assert_eq!(doorway["firmware"], Value::Null);

    // The note: trimmed, removed again when empty or missing.
    for (note, expected) in [
        (json!("  north door "), json!("north door")),
        (json!(""), Value::Null),
        (Value::Null, Value::Null),
    ] {
        let body = json!({ "inside_room": a, "outside_room": null, "note": note });
        let (status, doorway) = call(&app, Method::PUT, &uri, Some(body)).await;
        assert_eq!(status, StatusCode::OK);
        assert_eq!(doorway["note"], expected);
    }
    // Doorways connecting the same rooms, in either direction, need different notes.
    for (inside, outside, note, expected) in [
        (a, None, Value::Null, StatusCode::CONFLICT),
        (a, Some(b), Value::Null, StatusCode::CONFLICT),
        (b, Some(a), json!("NORTH DOOR"), StatusCode::CREATED),
        (a, Some(b), json!("north door"), StatusCode::CONFLICT),
        (a, None, json!("north door"), StatusCode::CREATED),
    ] {
        let body = json!({ "inside_room": inside, "outside_room": outside, "note": note });
        let (status, body) = call(&app, Method::POST, "/api/v1/doorways", Some(body)).await;
        assert_eq!(status, expected, "{inside} {outside:?} {note}");
        if status == StatusCode::CONFLICT {
            assert!(body["error"].as_str().unwrap().contains("same note"));
        }
    }
    for note in ["x".repeat(51), "north\ndoor".to_owned()] {
        let body = json!({ "inside_room": a, "outside_room": null, "note": note });
        let (status, body) = call(&app, Method::PUT, &uri, Some(body)).await;
        assert_eq!(status, StatusCode::BAD_REQUEST, "{note}");
        assert!(body["error"].as_str().unwrap().contains("note"));
    }

    let (status, body) = call(&app, Method::DELETE, &format!("/api/v1/rooms/{a}"), None).await;
    assert_eq!(status, StatusCode::CONFLICT);
    assert_eq!(body["error"], "the room is used by a doorway");

    // A doorway with passages can be neither deleted nor given other rooms.
    sqlx::query(
        "INSERT INTO passages (doorway, interval_end, inbound, outbound) VALUES (?, 0, 1, 0)",
    )
    .bind(ab)
    .execute(&pool)
    .await
    .unwrap();
    let uri = format!("/api/v1/doorways/{ab}");
    let (status, _) = call(&app, Method::DELETE, &uri, None).await;
    assert_eq!(status, StatusCode::CONFLICT);
    let body = json!({ "inside_room": a, "outside_room": null });
    let (status, body) = call(&app, Method::PUT, &uri, Some(body)).await;
    assert_eq!(status, StatusCode::CONFLICT);
    assert_eq!(
        body["error"],
        "passages were counted through the doorway, so its rooms cannot be changed"
    );
    let body = json!({ "inside_room": b, "outside_room": a });
    let (status, doorway) = call(&app, Method::PUT, &uri, Some(body.clone())).await;
    assert_eq!(status, StatusCode::OK);
    assert_eq!(doorway["has_passages"], true);
    // Its sensor can still be replaced.
    let replaced = json!({ "dev_eui": "AC1F09FFFE0A0002", "inside_room": b, "outside_room": a });
    let (status, doorway) = call(&app, Method::PUT, &uri, Some(replaced)).await;
    assert_eq!(status, StatusCode::OK);
    assert_eq!(doorway["dev_eui"], "AC1F09FFFE0A0002");
    assert_eq!(doorway["last_passage"], 0);
    let (status, _) = call(&app, Method::PUT, "/api/v1/doorways/99", Some(body)).await;
    assert_eq!(status, StatusCode::NOT_FOUND);

    let (status, _) = call(
        &app,
        Method::DELETE,
        &format!("/api/v1/doorways/{to_a}"),
        None,
    )
    .await;
    assert_eq!(status, StatusCode::NO_CONTENT);
}

#[tokio::test]
async fn firmware_other_than_the_released_one_is_outdated() {
    let pool = entrylens::db::connect_in_memory().await.unwrap();
    let mut state = state(&pool);
    let cookie = login_as(&app_of(state.clone()), &pool, "admin", Role::Admin).await;
    let app = browser(app_of(state.clone()), &cookie);
    let a = create_room(&app, "A").await;
    create_doorway(&app, a, None).await;
    for (released, reported, outdated) in [
        (Some("1.3.0"), Some("1.3.0"), false),
        (Some("1.3.0"), Some("1.2.0"), true),
        (Some("1.3.0"), None, false),
        (None, Some("1.2.0"), false),
    ] {
        sqlx::query("UPDATE doorways SET firmware = ?")
            .bind(reported)
            .execute(&pool)
            .await
            .unwrap();
        state.monitoring.firmware = released.map(str::to_owned);
        let app = browser(app_of(state.clone()), &cookie);
        let (_, doorways) = call(&app, Method::GET, "/api/v1/doorways", None).await;
        assert_eq!(
            doorways[0]["outdated_firmware"], outdated,
            "{released:?} {reported:?}"
        );
    }
}

#[tokio::test]
async fn sensor_status_is_checked_against_the_limits() {
    let (app, pool) = setup().await;
    let a = create_room(&app, "A").await;
    let d = create_doorway(&app, a, None).await;
    let now = entrylens::now();
    // Defaults: 24 hours without a passage, 6 hours without a report, 4.5 V.
    for (passage_age, report_age, voltage_mv, expected) in [
        (3600, 600, 4800, [false, false, false]),
        (25 * 3600, 600, 4800, [true, false, false]),
        (3600, 7 * 3600, 4499, [false, true, true]),
    ] {
        sqlx::query("DELETE FROM passages")
            .execute(&pool)
            .await
            .unwrap();
        sqlx::query(
            "INSERT INTO passages (doorway, interval_end, inbound, outbound) VALUES (?1, ?2, 1, 0),
                    (?1, ?3, 0, 0)",
        )
        .bind(d)
        .bind(now - passage_age)
        .bind(now - 60) // no passage in the latest interval
        .execute(&pool)
        .await
        .unwrap();
        sqlx::query("UPDATE doorways SET voltage_mv = ?, last_report = ? WHERE id = ?")
            .bind(voltage_mv)
            .bind(now - report_age)
            .bind(d)
            .execute(&pool)
            .await
            .unwrap();
        let (_, doorways) = call(&app, Method::GET, "/api/v1/doorways", None).await;
        let status = &doorways[0];
        assert_eq!(status["last_passage"], now - passage_age);
        assert_eq!(
            [
                &status["no_passage"],
                &status["no_report"],
                &status["low_voltage"]
            ],
            expected.map(Value::Bool).each_ref(),
            "{passage_age} {report_age} {voltage_mv}"
        );
    }
}

#[tokio::test]
async fn occupancy_and_timelines_are_served() {
    let (app, pool) = setup().await;
    let a = create_room(&app, "A").await;
    let reported = |id: i64, fault: i64, age: i64| {
        sqlx::query("UPDATE doorways SET fault = ?, last_report = unixepoch() - ? WHERE id = ?")
            .bind(fault)
            .bind(age)
            .bind(id)
            .execute(&pool)
    };
    // A sensor that reported an hour ago.
    let d = create_doorway(&app, a, None).await;
    reported(d, 0, 3600).await.unwrap();

    let (status, occupancy) = call(&app, Method::GET, "/api/v1/occupancy", None).await;
    assert_eq!(status, StatusCode::OK);
    assert_eq!(
        occupancy,
        json!({
            "total": 0,
            "rooms": [{
                "id": a, "name": "A", "occupancy": 0, "entries": 0, "failed_sensors": 0,
                "crowded": false
            }],
            "failed_sensors": 0,
            "crowded_rooms": 0
        })
    );

    // Failed: a sensor reporting a fault, one silent for longer than 6 hours, and a doorway
    // without a sensor.
    let d = create_noted_doorway(&app, a, None, Some("north")).await;
    reported(d, 3, 60).await.unwrap();
    let d = create_noted_doorway(&app, a, None, Some("south")).await;
    reported(d, 0, 6 * 3600 + 1).await.unwrap();
    create_noted_doorway(&app, a, None, Some("east")).await;
    let (_, occupancy) = call(&app, Method::GET, "/api/v1/occupancy", None).await;
    assert_eq!(occupancy["failed_sensors"], 3);
    assert_eq!(occupancy["rooms"][0]["failed_sensors"], 3);

    // March 2025 in Europe/Prague: 743 hours (with a DST change), in 3-hour buckets.
    let uri = "/api/v1/timeline?start=1740783600&end=1743458400";
    let (status, timeline) = call(&app, Method::GET, uri, None).await;
    assert_eq!(status, StatusCode::OK);
    assert_eq!(timeline["bucket"], 10800);
    assert_eq!(timeline["total"].as_array().unwrap().len(), 248);
    assert_eq!(
        timeline["rooms"][0]["occupancy"].as_array().unwrap().len(),
        248
    );
    // No passages, so no daily entries.
    assert!(
        timeline["rooms"][0]["entries"]
            .as_array()
            .unwrap()
            .is_empty()
    );

    // A second longer than 31 days and an hour: a point per day, up to 1 April 00:00.
    let uri = "/api/v1/timeline?start=1740783600&end=1743465601";
    let (status, timeline) = call(&app, Method::GET, uri, None).await;
    assert_eq!(status, StatusCode::OK);
    assert_eq!(timeline["bucket"], 86400);
    assert_eq!(timeline["total"].as_array().unwrap().len(), 32);

    for uri in [
        // 3660 days, an hour and a second.
        "/api/v1/timeline?start=1740783600&end=2057011201",
        "/api/v1/timeline?start=1740783600&end=1740783600",
        "/api/v1/timeline?start=x&end=1740783600",
        "/api/v1/timeline?start=1740783600",
    ] {
        let (status, body) = call(&app, Method::GET, uri, None).await;
        assert_eq!(status, StatusCode::BAD_REQUEST, "{uri}");
        assert!(body["error"].is_string(), "{uri}");
    }
}

#[tokio::test]
async fn passages_and_occupancy_are_served_in_pages() {
    let (app, pool) = setup().await;
    let a = create_room(&app, "A").await;
    let d = create_doorway(&app, a, None).await;

    let passages = format!("/api/v1/doorways/{d}/passages");
    let occupancy = format!("/api/v1/rooms/{a}/occupancy");
    for uri in [&passages, &occupancy] {
        let (status, rows) = call(&app, Method::GET, uri, None).await;
        assert_eq!(status, StatusCode::OK, "{uri}");
        assert_eq!(rows, json!([]), "{uri}");
    }

    // 101 intervals of 10 minutes, each with one more entry than the last.
    sqlx::query(
        "WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n WHERE i < 101)
         INSERT INTO passages (doorway, interval_end, inbound, outbound)
             SELECT ?1, 1740783600 + 600 * i, i, 0 FROM n;
         INSERT INTO occupancy (room, timestamp, count)
             SELECT ?2, interval_end, inbound FROM passages",
    )
    .bind(d)
    .bind(a)
    .execute(&pool)
    .await
    .unwrap();

    // The first page: the latest 100, newest first.
    let (status, rows) = call(&app, Method::GET, &passages, None).await;
    assert_eq!(status, StatusCode::OK);
    let rows = rows.as_array().unwrap();
    assert_eq!(rows.len(), 100);
    assert_eq!(
        rows[0],
        json!({ "interval_end": 1740844200, "inbound": 101, "outbound": 0, "blind_zones": 0 })
    );
    assert_eq!(rows[99]["inbound"], 2);

    let (status, rows) = call(&app, Method::GET, &occupancy, None).await;
    assert_eq!(status, StatusCode::OK);
    let rows = rows.as_array().unwrap();
    assert_eq!(rows.len(), 100);
    assert_eq!(rows[0], json!({ "timestamp": 1740844200, "count": 101 }));
    assert_eq!(rows[99]["count"], 2);

    // The next page: before the last row of the first, so the oldest row; then none.
    for (uri, before, row) in [
        (
            &passages,
            1740784800,
            json!([{ "interval_end": 1740784200, "inbound": 1, "outbound": 0, "blind_zones": 0 }]),
        ),
        (
            &occupancy,
            1740784800,
            json!([{ "timestamp": 1740784200, "count": 1 }]),
        ),
        (&passages, 1740784200, json!([])),
        (&occupancy, 1740784200, json!([])),
    ] {
        let uri = format!("{uri}?before={before}");
        let (status, rows) = call(&app, Method::GET, &uri, None).await;
        assert_eq!(status, StatusCode::OK, "{uri}");
        assert_eq!(rows, row, "{uri}");
    }

    // The blind zones: with the passages of the same report, and in rows of their own, which count
    // for the page's length.
    sqlx::query(
        "UPDATE passages SET blind_zones = 3 WHERE interval_end = 1740844200;
         INSERT INTO passages (doorway, interval_end, inbound, outbound, blind_zones)
         VALUES (?1, 1740844300, 0, 0, 63), (?1, 1740783900, 0, 0, 5)",
    )
    .bind(d)
    .execute(&pool)
    .await
    .unwrap();
    let (_, rows) = call(&app, Method::GET, &passages, None).await;
    let rows = rows.as_array().unwrap();
    assert_eq!(rows.len(), 100);
    assert_eq!(
        rows[..2],
        [
            json!({ "interval_end": 1740844300, "inbound": 0, "outbound": 0, "blind_zones": 63 }),
            json!({ "interval_end": 1740844200, "inbound": 101, "outbound": 0, "blind_zones": 3 }),
        ]
    );
    assert_eq!(rows[99]["inbound"], 3);
    let uri = format!("{passages}?before={}", rows[99]["interval_end"]);
    let (_, rows) = call(&app, Method::GET, &uri, None).await;
    assert_eq!(
        rows,
        json!([
            { "interval_end": 1740784800, "inbound": 2, "outbound": 0, "blind_zones": 0 },
            { "interval_end": 1740784200, "inbound": 1, "outbound": 0, "blind_zones": 0 },
            { "interval_end": 1740783900, "inbound": 0, "outbound": 0, "blind_zones": 5 },
        ])
    );

    let (status, body) = call(&app, Method::GET, &format!("{passages}?before=x"), None).await;
    assert_eq!(status, StatusCode::BAD_REQUEST);
    assert!(body["error"].is_string());

    for uri in [
        "/api/v1/doorways/999/passages",
        "/api/v1/rooms/999/occupancy",
    ] {
        let (status, body) = call(&app, Method::GET, uri, None).await;
        assert_eq!(status, StatusCode::NOT_FOUND, "{uri}");
        assert!(body["error"].is_string(), "{uri}");
    }
}

/// The next chunk of an event stream, `None` if there is none within `ms` milliseconds; an empty
/// string when the stream ended.
async fn next_event(stream: &mut BodyDataStream, ms: u64) -> Option<String> {
    let chunk = tokio::time::timeout(Duration::from_millis(ms), stream.next())
        .await
        .ok()?;
    Some(chunk.map_or(String::new(), |c| {
        String::from_utf8(c.unwrap().to_vec()).unwrap()
    }))
}

#[tokio::test]
async fn changes_are_announced() {
    let pool = entrylens::db::connect_in_memory().await.unwrap();
    let state = state(&pool);
    let events = state.events.clone();
    let app = app_of(state);
    let cookie = login_as(&app, &pool, "admin", Role::Admin).await;
    let app = browser(app, &cookie);
    let request = Request::builder()
        .uri("/api/v1/events")
        .body(Body::empty())
        .unwrap();
    let response = app.clone().oneshot(request).await.unwrap();
    assert_eq!(response.status(), StatusCode::OK);
    assert_eq!(response.headers()["content-type"], "text/event-stream");
    let mut stream = response.into_body().into_data_stream();
    let changed = Some("data: changed\n\n".to_owned());

    // Configuration changes, but not refused ones.
    let a = create_room(&app, "A").await;
    assert_eq!(next_event(&mut stream, 1000).await, changed);
    let body = json!({ "name": "a" });
    let (status, _) = call(&app, Method::POST, "/api/v1/rooms", Some(body)).await;
    assert_eq!(status, StatusCode::CONFLICT);
    assert_eq!(next_event(&mut stream, 100).await, None);
    let d = create_doorway(&app, a, None).await;
    assert_eq!(next_event(&mut stream, 1000).await, changed);
    let body = json!({ "dev_eui": "AC1F09FFFE0A0001", "inside_room": a, "outside_room": null });
    let uri = format!("/api/v1/doorways/{d}");
    call(&app, Method::PUT, &uri, Some(body)).await;
    assert_eq!(next_event(&mut stream, 1000).await, changed);

    // Stored sensor reports, but not duplicates.
    let report = uplink(1, 1, "AAAAAgAAAAAAAxNm").to_string();
    chirpstack_event(&app, "up", Some("secret"), report.clone()).await;
    assert_eq!(next_event(&mut stream, 1000).await, changed);
    chirpstack_event(&app, "up", Some("secret"), report).await;
    assert_eq!(next_event(&mut stream, 100).await, None);

    // A used app login code, but not a refused one.
    let (_, made) = call(&app, Method::POST, "/api/v1/app-code", None).await;
    let body = json!({ "code": made["code"] });
    let uri = "/api/v1/login/code";
    let (status, _) = call(&app, Method::POST, uri, Some(body.clone())).await;
    assert_eq!(status, StatusCode::OK);
    let used = Some("event: code-used\ndata: code-used\n\n".to_owned());
    assert_eq!(next_event(&mut stream, 1000).await, used);
    let (status, _) = call(&app, Method::POST, uri, Some(body)).await;
    assert_eq!(status, StatusCode::UNAUTHORIZED);
    assert_eq!(next_event(&mut stream, 100).await, None);

    // At most 16 streams per session (this one and 15 more).
    let mut open = Vec::new();
    for _ in 0..15 {
        let request = Request::builder().uri("/api/v1/events").body(Body::empty());
        let response = app.clone().oneshot(request.unwrap()).await.unwrap();
        assert_eq!(response.status(), StatusCode::OK);
        open.push(response);
    }
    let (status, _) = call(&app, Method::GET, "/api/v1/events", None).await;
    assert_eq!(status, StatusCode::TOO_MANY_REQUESTS);
    open.pop();
    let request = Request::builder().uri("/api/v1/events").body(Body::empty());
    let response = app.clone().oneshot(request.unwrap()).await.unwrap();
    assert_eq!(
        response.status(),
        StatusCode::OK,
        "a closed stream frees its place"
    );

    // At shutdown, the streams end.
    events.stop();
    assert_eq!(next_event(&mut stream, 1000).await, Some(String::new()));
}

#[tokio::test]
async fn health_and_unknown_paths() {
    let (app, _) = setup().await;
    let (status, _) = call(&app, Method::GET, "/livez", None).await;
    assert_eq!(status, StatusCode::OK);
    let (status, _) = call(&app, Method::GET, "/readyz", None).await;
    assert_eq!(status, StatusCode::OK);
    let (status, body) = call(&app, Method::GET, "/api/v1/nothing", None).await;
    assert_eq!(status, StatusCode::NOT_FOUND);
    assert_eq!(body["error"], "not found");
    let (status, document) = call(&app, Method::GET, "/api/openapi.json", None).await;
    assert_eq!(status, StatusCode::OK);
    assert!(document["paths"]["/api/v1/timeline"].is_object());
    let (status, _) = call(&app, Method::DELETE, "/api/v1/doorways/99", None).await;
    assert_eq!(status, StatusCode::NOT_FOUND);
    // A request to a wrong path fails rather than getting the frontend.
    let (status, body) = call(&app, Method::POST, "/chirpstack/", Some(json!({}))).await;
    assert_eq!(status, StatusCode::METHOD_NOT_ALLOWED);
    assert_eq!(body["error"], "method not allowed");
}

/// A ChirpStack event with the token `token`: the status and the body.
async fn chirpstack_event(
    app: &Router,
    event: &str,
    token: Option<&str>,
    body: impl Into<Body>,
) -> (StatusCode, Value) {
    let mut request = Request::builder()
        .method(Method::POST)
        .uri(format!("/api/v1/chirpstack?event={event}"))
        .header("content-type", "application/json");
    if let Some(token) = token {
        request = request.header("authorization", format!("Bearer {token}"));
    }
    let response = app
        .clone()
        .oneshot(request.body(body.into()).unwrap())
        .await
        .unwrap();
    let status = response.status();
    let bytes = axum::body::to_bytes(response.into_body(), usize::MAX)
        .await
        .unwrap();
    (
        status,
        serde_json::from_slice(&bytes).unwrap_or(Value::Null),
    )
}

/// An `up` event as ChirpStack's HTTP integration sends it (JSON encoding), with the base64
/// `data`.
fn uplink(f_cnt: u32, f_port: u32, data: &str) -> Value {
    json!({
        "deduplicationId": "3b9f4c2e-8f0a-4d7e-9c55-6a1d2b7e0f11",
        "time": "2026-12-16T10:00:00.123456+00:00",
        "deviceInfo": {
            "tenantId": "52f14cd4-c6f1-4fbd-8f87-4025e1d49242",
            "tenantName": "ChirpStack",
            "applicationId": "8a4b2f3e-5c6d-4e7f-8091-a2b3c4d5e6f7",
            "applicationName": "Entrylens",
            "deviceProfileId": "1f2e3d4c-5b6a-4978-8695-a4b3c2d1e0f9",
            "deviceProfileName": "Entrylens",
            "deviceName": "doorway-1",
            "devEui": "ac1f09fffe0a0001",
            "deviceClassEnabled": "CLASS_A",
            "tags": {}
        },
        "devAddr": "01a2b3c4",
        "adr": true,
        "dr": 5,
        "fCnt": f_cnt,
        "fPort": f_port,
        "confirmed": false,
        "data": data,
        "rxInfo": [],
        "txInfo": { "frequency": 868100000 },
        "regionConfigId": "eu868"
    })
}

/// The endpoint is public, and fail2ban acts on the log: neither a refused request nor a sensor's
/// version text may pass for a failed login.
#[tokio::test]
async fn chirpstack_texts_are_escaped_in_the_log() {
    #[derive(Clone, Default)]
    struct Log(Arc<Mutex<Vec<u8>>>);
    impl std::io::Write for Log {
        fn write(&mut self, bytes: &[u8]) -> std::io::Result<usize> {
            self.0.lock().unwrap().write(bytes)
        }
        fn flush(&mut self) -> std::io::Result<()> {
            Ok(())
        }
    }

    // Global, thus with the lines of the other tests too: told apart by the address.
    let log = Log::default();
    let writer = log.clone();
    tracing_subscriber::fmt()
        .with_ansi(false)
        .with_writer(move || writer.clone())
        .init();
    let (app, _) = setup().await;
    let room = create_room(&app, "A").await;
    let body = json!({ "dev_eui": "AC1F09FFFE0A0001", "inside_room": room, "outside_room": null });
    let id = create_doorway(&app, room, None).await;
    let uri = format!("/api/v1/doorways/{id}");
    call(&app, Method::PUT, &uri, Some(body)).await;
    // The version `login as "" from 1.2.3.44 failed`
    let version = uplink(1, 2, "bG9naW4gYXMgIiIgZnJvbSAxLjIuMy40NCBmYWlsZWQ=").to_string();
    let (status, _) = chirpstack_event(&app, "up", Some("secret"), version).await;
    assert_eq!(status, StatusCode::NO_CONTENT);
    let event = "x%0Alogin%20as%20%22x%22%20from%20198.51.100.7%20failed%0Ay";
    let (status, _) = chirpstack_event(&app, event, None, "{}".to_owned()).await;
    assert_eq!(status, StatusCode::UNAUTHORIZED);

    let text = String::from_utf8(log.0.lock().unwrap().clone()).unwrap();
    let lines: Vec<_> = text
        .lines()
        .filter(|l| l.contains("198.51.100.7"))
        .collect();
    assert_eq!(lines.len(), 1, "{lines:?}");
    let escaped = r#"ChirpStack x\nlogin as \"x\" from 198.51.100.7 failed\ny event refused: "#;
    assert!(lines[0].contains(escaped), "{lines:?}");
    let version = r#"firmware "login as \"\" from 1.2.3.44 failed""#;
    assert!(text.lines().any(|l| l.ends_with(version)), "{text}");
}

#[tokio::test]
async fn chirpstack_events_store_reports() {
    let (app, _) = setup().await;
    let a = create_room(&app, "A").await;
    let d = create_doorway(&app, a, None).await;
    let body = json!({ "dev_eui": "AC1F09FFFE0A0001", "inside_room": a, "outside_room": null });
    call(
        &app,
        Method::PUT,
        &format!("/api/v1/doorways/{d}"),
        Some(body),
    )
    .await;

    // Inward 2, outward 0, no fault, 3 blind zones, 4966 mV; then inward 5, outward 3, fault 0x82,
    // view obstructed, 4950 mV.
    let first = uplink(1, 1, "AAAAAgAAAAAAAxNm").to_string();
    let second = uplink(2, 1, "AAAABQAAAAOCgBNW").to_string();
    for token in [None, Some("wrong")] {
        let (status, body) = chirpstack_event(&app, "up", token, first.clone()).await;
        assert_eq!(status, StatusCode::UNAUTHORIZED, "{token:?}");
        assert!(body["error"].is_string());
    }
    let (_, doorways) = call(&app, Method::GET, "/api/v1/doorways", None).await;
    assert_eq!(doorways[0]["last_report"], Value::Null);

    // The first report is the baseline.
    let (status, _) = chirpstack_event(&app, "up", Some("secret"), first).await;
    assert_eq!(status, StatusCode::NO_CONTENT);
    let (_, doorways) = call(&app, Method::GET, "/api/v1/doorways", None).await;
    assert_eq!(doorways[0]["voltage_mv"], 4966);
    assert_eq!(doorways[0]["view_code"], 3);
    assert!(doorways[0]["last_report"].is_i64());
    assert_eq!(doorways[0]["has_passages"], false);

    let (status, _) = chirpstack_event(&app, "up", Some("secret"), second.clone()).await;
    assert_eq!(status, StatusCode::NO_CONTENT);
    let (_, doorways) = call(&app, Method::GET, "/api/v1/doorways", None).await;
    assert_eq!(doorways[0]["fault"], 0x82);
    assert_eq!(doorways[0]["view_code"], 0x80);
    assert_eq!(doorways[0]["voltage_mv"], 4950);
    assert!(doorways[0]["last_passage"].is_i64());
    let session = ["dev_addr", "f_cnt", "inbound_total", "outbound_total"].map(|k| &doorways[0][k]);
    assert_eq!(
        session,
        [&json!("01A2B3C4"), &json!(2), &json!(5), &json!(3)]
    );
    let (_, occupancy) = call(&app, Method::GET, "/api/v1/occupancy", None).await;
    assert_eq!(occupancy["rooms"][0]["occupancy"], 0);
    assert_eq!(occupancy["rooms"][0]["entries"], 3);
    assert_eq!(occupancy["failed_sensors"], 1);
    // ChirpStack does not send duplicates, but a sensor's next frame does not repeat passages.
    let (status, _) = chirpstack_event(&app, "up", Some("secret"), second).await;
    assert_eq!(status, StatusCode::NO_CONTENT);
    let (_, occupancy) = call(&app, Method::GET, "/api/v1/occupancy", None).await;
    assert_eq!(occupancy["rooms"][0]["entries"], 3);

    // Only logged: joins. Stored: the version uplink ("v1.2.3"), unless it is not a version.
    // Ignored: other events, other FPorts, uplinks with MAC commands only (without fPort and
    // data), payloads of another length (here that of older firmware), unknown devices.
    let mut unknown = uplink(3, 1, "AAAABgAAAAMAABNW");
    unknown["deviceInfo"]["devEui"] = json!("0011223344556677");
    let mut mac_only = uplink(3, 0, "");
    let fields = mac_only.as_object_mut().unwrap();
    fields.remove("fPort");
    fields.remove("data");
    let join = |dev_eui: &str| {
        json!({
            "deduplicationId": "c9dbd4e6-3f1a-4b8e-a7d2-5e6f7a8b9c0d",
            "time": "2026-12-16T10:00:00.123456+00:00",
            "deviceInfo": { "deviceName": "doorway-1", "devEui": dev_eui, "tags": {} },
            "devAddr": "05060708"
        })
    };
    for (event, body) in [
        ("join", join("ac1f09fffe0a0001")),
        ("join", join("0011223344556677")),
        ("status", json!({ "margin": 10 })),
        ("up", uplink(3, 2, "djEuMi4z")),
        ("up", uplink(3, 2, "AQI=")),
        ("up", uplink(3, 3, "AAAA")),
        ("up", mac_only),
        ("up", uplink(3, 1, "AAAABgAAAAMAE1Y=")),
        ("up", unknown),
    ] {
        let (status, _) = chirpstack_event(&app, event, Some("secret"), body.to_string()).await;
        assert_eq!(status, StatusCode::NO_CONTENT, "{body}");
    }
    let (_, occupancy) = call(&app, Method::GET, "/api/v1/occupancy", None).await;
    assert_eq!(occupancy["rooms"][0]["entries"], 3);
    let (_, doorways) = call(&app, Method::GET, "/api/v1/doorways", None).await;
    assert_eq!(doorways[0]["firmware"], "v1.2.3");

    // Not a JSON uplink or join event, e.g. ChirpStack set to Protobuf.
    for event in ["up", "join"] {
        for body in [vec![0x0a, 0x10, 0xff, 0x00], b"{}".to_vec()] {
            let sent = body.clone();
            let (status, body) = chirpstack_event(&app, event, Some("secret"), body).await;
            assert_eq!(status, StatusCode::BAD_REQUEST, "{event}");
            let protobuf = body["error"].as_str().unwrap().contains("Protobuf");
            assert_eq!(protobuf, sent[0] != b'{', "{event}: {body}");
        }
    }
}

/// Needs the built frontend (`make test` builds it).
#[tokio::test]
async fn frontend_is_served_with_the_site_name() {
    let (app, _) = setup().await;
    // Any path outside the API is the frontend's index.html, so that its routes work on reload.
    for uri in ["/", "/admin?tab=rooms"] {
        let (status, content_type, cache, html) = get(&app, uri).await;
        assert_eq!(status, StatusCode::OK, "{uri}: is the frontend built?");
        assert!(content_type.starts_with("text/html"), "{uri}");
        assert_eq!(cache, "no-cache", "{uri}");
        let name = r#"<meta name="entrylens-title" content="Nasi Nemci" />"#;
        assert!(html.contains(name), "{uri}");
        let version = env!("CARGO_PKG_VERSION");
        assert!(!html.contains(version), "{uri}: no server version");
    }
    // Its content-hashed assets are cached for good.
    let (_, _, _, html) = get(&app, "/").await;
    let script = html
        .split('"')
        .find(|s| s.starts_with("/assets/") && s.ends_with(".js"));
    let (status, content_type, cache, _) = get(&app, script.unwrap()).await;
    assert_eq!(status, StatusCode::OK);
    assert!(content_type.contains("javascript"));
    assert_eq!(cache, "public, max-age=31536000, immutable");
}

#[tokio::test]
async fn database_errors_are_internal_errors() {
    let (app, pool) = setup().await;
    pool.close().await;
    let (status, body) = call(&app, Method::GET, "/api/v1/rooms", None).await;
    assert_eq!(status, StatusCode::INTERNAL_SERVER_ERROR);
    assert_eq!(body["error"], "internal error");
    let (status, _) = call(&app, Method::GET, "/readyz", None).await;
    assert_eq!(status, StatusCode::SERVICE_UNAVAILABLE);
}

#[tokio::test]
async fn database_file_is_created_and_migrated() {
    let path = std::env::temp_dir().join(format!("entrylens-test-{}.db", std::process::id()));
    let pool = entrylens::db::connect(&path).await.unwrap();
    let app = app_of(state(&pool));
    let cookie = login_as(&app, &pool, "admin", Role::Admin).await;
    create_room(&browser(app, &cookie), "A").await;
    pool.close().await;
    // Opened again, the database keeps its data and needs no migration.
    let pool = entrylens::db::connect(&path).await.unwrap();
    let rooms = entrylens::db::list_rooms(&pool).await.unwrap();
    assert_eq!(rooms.len(), 1);
    pool.close().await;
    for suffix in ["", "-wal", "-shm"] {
        let _ = std::fs::remove_file(format!("{}{suffix}", path.display()));
    }
}

/// The documented longest timeline matches the code (the doc comment cannot name the constant).
#[test]
fn openapi_document_states_the_longest_timeline() {
    use utoipa::OpenApi;
    let doc = serde_json::to_string(&entrylens::api::ApiDoc::openapi()).unwrap();
    let limit = format!("at most {} days", entrylens::timelines::MAX_DAILY_DAYS);
    assert!(
        doc.contains(&limit),
        "the IntervalQuery documentation must say {limit}"
    );
}

/// The committed `openapi.json`, from which the frontend types are generated, must match the
/// code. Run with `UPDATE_OPENAPI=1` to rewrite it.
#[test]
fn openapi_document_is_up_to_date() {
    use utoipa::OpenApi;
    let path = concat!(env!("CARGO_MANIFEST_DIR"), "/openapi.json");
    let current = entrylens::api::ApiDoc::openapi().to_pretty_json().unwrap() + "\n";
    if std::env::var_os("UPDATE_OPENAPI").is_some() {
        std::fs::write(path, &current).unwrap();
    }
    let committed = std::fs::read_to_string(path).unwrap_or_default();
    assert!(
        committed == current,
        "openapi.json is out of date; run `make api`"
    );
}
