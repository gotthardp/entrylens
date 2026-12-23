// SPDX-License-Identifier: MPL-2.0

//! The users, managed with `entrylens user`, and their passwords.

use std::sync::OnceLock;

use argon2::{Argon2, PasswordHasher, PasswordVerifier};
use sqlx::SqlitePool;
use sqlx::error::ErrorKind;

use super::{Role, Turn, User};

/// Shortest accepted password, in characters.
pub const MIN_PASSWORD_LEN: usize = 12;
/// Longest accepted password, in bytes, so that a login cannot make the server hash megabytes.
const MAX_PASSWORD_LEN: usize = 256;

/// The password's Argon2id hash (with the recommended parameters and a random salt) in the PHC
/// string format, which records them.
fn hash(password: &str) -> Result<String, String> {
    Argon2::default()
        .hash_password(password.as_bytes())
        .map(|h| h.to_string())
        .map_err(|e| format!("cannot hash the password: {e}"))
}

fn verify(password: &str, hash: &str) -> bool {
    password.len() <= MAX_PASSWORD_LEN
        && Argon2::default()
            .verify_password(password.as_bytes(), hash)
            .is_ok()
}

/// A hash to check the password of an unknown user against, so that a login takes as long
/// whether or not the user exists.
fn dummy_hash() -> &'static str {
    static DUMMY: OnceLock<String> = OnceLock::new();
    DUMMY.get_or_init(|| hash("not any user's password").unwrap_or_default())
}

/// The user `name`, if `password` is theirs. The hash is checked off the async runtime: it takes
/// tens of milliseconds by design. It ends the `turn`, also when the client disconnects meanwhile.
pub async fn check_login(
    pool: &SqlitePool,
    name: &str,
    password: &str,
    turn: Turn,
) -> sqlx::Result<Option<User>> {
    let found: Option<(i64, String, Role, String)> =
        sqlx::query_as("SELECT id, name, role, password FROM users WHERE name = ?")
            .bind(name.trim())
            .fetch_optional(pool)
            .await?;
    let password = password.to_owned();
    let stored = found.as_ref().map(|f| f.3.clone());
    let matches = tokio::task::spawn_blocking(move || {
        let _turn = turn;
        verify(&password, stored.as_deref().unwrap_or_else(|| dummy_hash()))
    })
    .await
    .unwrap_or(false);
    Ok(found
        .filter(|_| matches)
        .map(|(id, name, role, _)| User { id, name, role }))
}

/// The name without leading and trailing spaces, if it is valid: 1-50 characters, none of them
/// control characters.
pub fn valid_name(name: &str) -> Result<&str, String> {
    let name = name.trim();
    match name.chars().count() {
        0 => Err("the user name must not be empty".to_owned()),
        1..=50 if !name.chars().any(char::is_control) => Ok(name),
        1..=50 => Err("the user name must not contain control characters".to_owned()),
        _ => Err("the user name must have at most 50 characters".to_owned()),
    }
}

pub fn valid_password(password: &str) -> Result<(), String> {
    if password.chars().count() < MIN_PASSWORD_LEN {
        return Err(format!(
            "the password must have at least {MIN_PASSWORD_LEN} characters"
        ));
    }
    if password.len() > MAX_PASSWORD_LEN {
        return Err(format!(
            "the password must have at most {MAX_PASSWORD_LEN} bytes"
        ));
    }
    Ok(())
}

pub async fn add_user(
    pool: &SqlitePool,
    name: &str,
    password: &str,
    role: Role,
) -> Result<(), String> {
    let name = valid_name(name)?;
    valid_password(password)?;
    let hash = hash(password)?;
    sqlx::query("INSERT INTO users (name, password, role) VALUES (?, ?, ?)")
        .bind(name)
        .bind(hash)
        .bind(role)
        .execute(pool)
        .await
        .map_err(|e| match e.as_database_error().map(|d| d.kind()) {
            Some(ErrorKind::UniqueViolation) => format!("a user named \"{name}\" already exists"),
            _ => e.to_string(),
        })?;
    Ok(())
}

/// Sets a user's password, ends their sessions and deletes their app login codes.
pub async fn set_password(pool: &SqlitePool, name: &str, password: &str) -> Result<(), String> {
    valid_password(password)?;
    let hash = hash(password)?;
    let mut tx = pool.begin().await.map_err(|e| e.to_string())?;
    let id: Option<i64> =
        sqlx::query_scalar("UPDATE users SET password = ? WHERE name = ? RETURNING id")
            .bind(hash)
            .bind(name.trim())
            .fetch_optional(&mut *tx)
            .await
            .map_err(|e| e.to_string())?;
    let id = id.ok_or_else(|| format!("no user is named \"{}\"", name.trim()))?;
    for delete in [
        "DELETE FROM sessions WHERE user = ?",
        "DELETE FROM login_codes WHERE user = ?",
    ] {
        sqlx::query(delete)
            .bind(id)
            .execute(&mut *tx)
            .await
            .map_err(|e| e.to_string())?;
    }
    tx.commit().await.map_err(|e| e.to_string())
}

/// Removes a user, and with them their sessions and app login codes.
pub async fn remove_user(pool: &SqlitePool, name: &str) -> Result<(), String> {
    let result = sqlx::query("DELETE FROM users WHERE name = ?")
        .bind(name.trim())
        .execute(pool)
        .await
        .map_err(|e| e.to_string())?;
    match result.rows_affected() {
        0 => Err(format!("no user is named \"{}\"", name.trim())),
        _ => Ok(()),
    }
}

/// The names of the users whose password is their name, like the development users'
/// (`dev-users.sql`); one hash check per user, off the async runtime.
pub async fn users_with_name_as_password(pool: &SqlitePool) -> sqlx::Result<Vec<String>> {
    let users: Vec<(String, String)> =
        sqlx::query_as("SELECT name, password FROM users ORDER BY name")
            .fetch_all(pool)
            .await?;
    let weak = tokio::task::spawn_blocking(move || {
        users
            .into_iter()
            .filter(|(name, hash)| verify(name, hash))
            .map(|(name, _)| name)
            .collect()
    });
    Ok(weak.await.unwrap_or_default())
}

/// The users' names and roles, sorted by name.
pub async fn list_users(pool: &SqlitePool) -> sqlx::Result<Vec<(String, Role)>> {
    sqlx::query_as("SELECT name, role FROM users ORDER BY name")
        .fetch_all(pool)
        .await
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn passwords_are_hashed_and_verified() {
        let h = hash("correct horse battery").unwrap();
        assert!(h.starts_with("$argon2id$"));
        assert!(verify("correct horse battery", &h));
        assert!(!verify("correct horse batterY", &h));
        assert_ne!(h, hash("correct horse battery").unwrap(), "a random salt");
        assert!(!verify(&"x".repeat(MAX_PASSWORD_LEN + 1), &h));
    }

    #[test]
    fn names_and_passwords_are_validated() {
        assert_eq!(valid_name("  Kasa 1 ").unwrap(), "Kasa 1");
        assert!(valid_name(" ").is_err());
        assert!(valid_name("a\tb").is_err());
        assert!(valid_name(&"a".repeat(51)).is_err());
        assert!(valid_password("eleven char").is_err());
        assert!(valid_password("twelve chars").is_ok());
    }
}
