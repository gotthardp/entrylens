// SPDX-License-Identifier: MPL-2.0

//! The login sessions, the one-time codes that log the Android app in, and the session cookie.

use axum::http::{HeaderMap, HeaderValue, header};
use base64::Engine;
use base64::engine::general_purpose::URL_SAFE_NO_PAD;
use sha2::{Digest, Sha256};
use sqlx::{SqliteExecutor, SqlitePool};

use super::{Role, User};
use crate::config::Http;

/// A login session: the hash of its token, and its user.
#[derive(Debug, Clone)]
pub struct Session {
    pub token: [u8; 32],
    pub user: User,
}

/// A random token: 256 bits in base64url.
fn random_token() -> sqlx::Result<String> {
    let mut bytes = [0u8; 32];
    getrandom::fill(&mut bytes)
        .map_err(|e| sqlx::Error::Io(std::io::Error::other(e.to_string())))?;
    Ok(URL_SAFE_NO_PAD.encode(bytes))
}

/// The database keeps only the hash of a session's token (and of an app login code), so that its
/// contents give no session.
fn token_hash(token: &str) -> [u8; 32] {
    Sha256::digest(token.as_bytes()).into()
}

/// How long the sessions last, in seconds: unused, and in all.
fn lifetimes(http: &Http) -> (i64, i64) {
    (
        i64::from(http.session_idle_days) * 86400,
        i64::from(http.session_max_days) * 86400,
    )
}

/// A new session of `user`; its token, for the cookie.
pub async fn create_session(
    db: impl SqliteExecutor<'_>,
    user: i64,
    now: i64,
) -> sqlx::Result<String> {
    let token = random_token()?;
    sqlx::query("INSERT INTO sessions (token, user, created, last_used) VALUES (?, ?, ?, ?)")
        .bind(&token_hash(&token)[..])
        .bind(user)
        .bind(now)
        .bind(now)
        .execute(db)
        .await?;
    Ok(token)
}

/// The session of `token`, unless it ended; marks it used (at most once a minute, to save
/// writes).
pub(super) async fn session(
    pool: &SqlitePool,
    token: &str,
    http: &Http,
    now: i64,
) -> sqlx::Result<Option<Session>> {
    let (idle, max) = lifetimes(http);
    let hash = token_hash(token);
    let found: Option<(i64, String, Role, i64)> = sqlx::query_as(
        "SELECT u.id, u.name, u.role, s.last_used FROM sessions s JOIN users u ON u.id = s.user
         WHERE s.token = ?1 AND s.created > ?2 - ?3 AND s.last_used > ?2 - ?4",
    )
    .bind(&hash[..])
    .bind(now)
    .bind(max)
    .bind(idle)
    .fetch_optional(pool)
    .await?;
    let Some((id, name, role, last_used)) = found else {
        return Ok(None);
    };
    if last_used < now - 60 {
        sqlx::query("UPDATE sessions SET last_used = ? WHERE token = ?")
            .bind(now)
            .bind(&hash[..])
            .execute(pool)
            .await?;
    }
    Ok(Some(Session {
        token: hash,
        user: User { id, name, role },
    }))
}

/// Restarts both lifetimes of the session `token` (its hash): a page of it is open.
pub async fn renew_session(pool: &SqlitePool, token: &[u8; 32], now: i64) -> sqlx::Result<()> {
    sqlx::query("UPDATE sessions SET created = ?1, last_used = ?1 WHERE token = ?2")
        .bind(now)
        .bind(&token[..])
        .execute(pool)
        .await?;
    Ok(())
}

pub async fn end_session(pool: &SqlitePool, token: &[u8; 32]) -> sqlx::Result<()> {
    sqlx::query("DELETE FROM sessions WHERE token = ?")
        .bind(&token[..])
        .execute(pool)
        .await?;
    Ok(())
}

/// Deletes the sessions that ended unused or old, and the expired app login codes.
pub async fn purge_sessions(pool: &SqlitePool, http: &Http, now: i64) -> sqlx::Result<()> {
    let (idle, max) = lifetimes(http);
    sqlx::query("DELETE FROM sessions WHERE created <= ?1 - ?2 OR last_used <= ?1 - ?3")
        .bind(now)
        .bind(max)
        .bind(idle)
        .execute(pool)
        .await?;
    purge_login_codes(pool, now).await
}

// The app login codes

/// How long an app login code is valid, in seconds. The page that shows it gets a new one after
/// half of it, so a code just scanned is still valid for the login.
pub const LOGIN_CODE_LIFETIME: i64 = 120;

async fn purge_login_codes(pool: &SqlitePool, now: i64) -> sqlx::Result<()> {
    sqlx::query("DELETE FROM login_codes WHERE expires <= ?")
        .bind(now)
        .execute(pool)
        .await?;
    Ok(())
}

/// A new one-time code that logs the Android app in as `user`. The earlier ones stay valid, so
/// neither a refresh nor a second page refuses a code being scanned; the expired are deleted.
pub async fn create_login_code(pool: &SqlitePool, user: i64, now: i64) -> sqlx::Result<String> {
    purge_login_codes(pool, now).await?;
    let code = random_token()?;
    sqlx::query("INSERT INTO login_codes (code, user, expires) VALUES (?, ?, ?)")
        .bind(&token_hash(&code)[..])
        .bind(user)
        .bind(now + LOGIN_CODE_LIFETIME)
        .execute(pool)
        .await?;
    Ok(code)
}

/// Exchanges an app login code for a new session of its user, whose token is returned too; `None`
/// if the code is unknown, used or expired. In one transaction, so a code works only once.
pub async fn use_login_code(
    pool: &SqlitePool,
    code: &str,
    now: i64,
) -> sqlx::Result<Option<(User, String)>> {
    let mut tx = pool.begin().await?;
    let id: Option<i64> =
        sqlx::query_scalar("DELETE FROM login_codes WHERE code = ? AND expires > ? RETURNING user")
            .bind(&token_hash(code)[..])
            .bind(now)
            .fetch_optional(&mut *tx)
            .await?;
    let Some(id) = id else {
        return Ok(None);
    };
    let user = sqlx::query_as("SELECT id, name, role FROM users WHERE id = ?")
        .bind(id)
        .fetch_one(&mut *tx)
        .await?;
    let token = create_session(&mut *tx, id, now).await?;
    tx.commit().await?;
    Ok(Some((user, token)))
}

// The session cookie

/// The cookie's name. Over HTTPS with the `__Host-` prefix: browsers then accept it only if it
/// is secure, for this host alone and the whole site.
fn cookie_name(http: &Http) -> &'static str {
    if http.secure_cookies {
        "__Host-entrylens"
    } else {
        "entrylens"
    }
}

/// The session token in the request's cookie, if any.
pub(super) fn cookie_token<'a>(headers: &'a HeaderMap, http: &Http) -> Option<&'a str> {
    let name = cookie_name(http);
    headers
        .get_all(header::COOKIE)
        .iter()
        .filter_map(|v| v.to_str().ok())
        .flat_map(|v| v.split(';'))
        .filter_map(|pair| pair.trim().split_once('='))
        .find(|(n, _)| *n == name)
        .map(|(_, value)| value)
}

/// The cookie of a new session: not readable by scripts (HttpOnly), sent only with requests
/// from this site (SameSite=Strict), and kept for the longest a session lasts.
pub fn session_cookie(token: &str, http: &Http) -> HeaderValue {
    cookie(token, i64::from(http.session_max_days) * 86400, http)
}

/// The request's session cookie again, kept for the longest a session lasts from now; `None`
/// without one.
pub fn renewed_cookie(headers: &HeaderMap, http: &Http) -> Option<HeaderValue> {
    cookie_token(headers, http).map(|token| session_cookie(token, http))
}

/// The cookie that removes the session's.
pub fn cleared_cookie(http: &Http) -> HeaderValue {
    cookie("", 0, http)
}

fn cookie(value: &str, max_age: i64, http: &Http) -> HeaderValue {
    let secure = if http.secure_cookies { "; Secure" } else { "" };
    let text = format!(
        "{}={value}; Path=/; HttpOnly; SameSite=Strict; Max-Age={max_age}{secure}",
        cookie_name(http)
    );
    // The token is base64url and the rest fixed text, all valid in a header.
    HeaderValue::try_from(text).expect("a valid cookie")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn cookies_are_read_and_written() {
        let mut http = Http::default();
        let cookie = session_cookie("abc", &http);
        assert_eq!(
            cookie,
            "__Host-entrylens=abc; Path=/; HttpOnly; SameSite=Strict; Max-Age=7776000; Secure"
        );
        let mut headers = HeaderMap::new();
        headers.insert(
            header::COOKIE,
            "x=1; __Host-entrylens=abc; y=2".parse().unwrap(),
        );
        assert_eq!(cookie_token(&headers, &http), Some("abc"));
        // Without HTTPS (development): no prefix, not Secure.
        http.secure_cookies = false;
        assert_eq!(cookie_token(&headers, &http), None);
        assert_eq!(
            cleared_cookie(&http),
            "entrylens=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0"
        );
    }
}
