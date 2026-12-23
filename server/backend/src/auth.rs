// SPDX-License-Identifier: MPL-2.0

//! Access control: the users and their passwords, the login sessions and their cookie, the login
//! throttling, and the middleware that lets a request through by its session's role.

mod access;
mod sessions;
mod throttle;
mod users;

use std::fmt;

use serde::{Deserialize, Serialize};
use utoipa::ToSchema;

pub use access::{ClientIp, require_admin, require_user, same_origin};
pub use sessions::{
    LOGIN_CODE_LIFETIME, Session, cleared_cookie, create_login_code, create_session, end_session,
    purge_sessions, renew_session, renewed_cookie, session_cookie, use_login_code,
};
pub use throttle::{Throttle, Turn};
pub use users::{
    MIN_PASSWORD_LEN, add_user, check_login, list_users, remove_user, set_password,
    users_with_name_as_password, valid_name, valid_password,
};

/// What a user may do.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize, sqlx::Type, ToSchema)]
#[serde(rename_all = "lowercase")]
#[sqlx(rename_all = "lowercase")]
pub enum Role {
    /// View the Monitoring page.
    Viewer,
    /// Everything: also the Configuration pages and every change.
    Admin,
}

impl fmt::Display for Role {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(match self {
            Role::Viewer => "viewer",
            Role::Admin => "admin",
        })
    }
}

#[derive(Debug, Clone, sqlx::FromRow)]
pub struct User {
    pub id: i64,
    pub name: String,
    pub role: Role,
}
