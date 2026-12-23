// SPDX-License-Identifier: MPL-2.0

//! The login throttling.

use std::collections::HashMap;
use std::sync::{Arc, Mutex};

use tokio::sync::OwnedMutexGuard;

/// Failures within this many seconds count together; a lockout lasts at most as long.
const THROTTLE_WINDOW: i64 = 900;
/// Failures allowed before a lockout.
const FREE_FAILURES: u32 = 5;
/// Entries above which those past their window are dropped.
const MAX_ENTRIES: usize = 10_000;

#[derive(Debug, Clone, Copy)]
struct Failures {
    count: u32,
    last: i64,
}

impl Failures {
    /// After [`FREE_FAILURES`], each failure locks out for twice as long as the previous one,
    /// from 15 seconds up to [`THROTTLE_WINDOW`].
    fn locked_until(&self) -> i64 {
        if self.count < FREE_FAILURES {
            return self.last;
        }
        let lockout = (15_i64 << (self.count - FREE_FAILURES).min(6)).min(THROTTLE_WINDOW);
        self.last + lockout
    }
}

/// Failed logins, per key (the client's address, the user name), in memory: they delay further
/// attempts with the same keys. A success clears its keys; so does a window without failures.
///
/// The passwords are checked one at a time, each in its [`Turn`]: a check takes 19 MB of memory,
/// and simultaneous logins would otherwise all be let through before the first failure is counted.
#[derive(Debug, Default)]
pub struct Throttle {
    failures: Mutex<HashMap<String, Failures>>,
    turn: Arc<tokio::sync::Mutex<()>>,
}

/// The right to check a password, until dropped.
pub type Turn = OwnedMutexGuard<()>;

impl Throttle {
    /// Waits for the turn to check a password.
    pub async fn turn(&self) -> Turn {
        self.turn.clone().lock_owned().await
    }

    /// Seconds until a login with `keys` may be tried; 0 if now.
    pub fn wait(&self, keys: &[String], now: i64) -> i64 {
        let failures = self.failures.lock().unwrap_or_else(|e| e.into_inner());
        keys.iter()
            .filter_map(|k| failures.get(k))
            .filter(|f| now - f.last <= THROTTLE_WINDOW)
            .map(|f| f.locked_until() - now)
            .max()
            .unwrap_or(0)
            .max(0)
    }

    /// Counts a failure. Called before the password is checked, as the client may disconnect during
    /// the check; [`Throttle::succeeded`] takes it back.
    pub fn failed(&self, keys: &[String], now: i64) {
        let mut failures = self.failures.lock().unwrap_or_else(|e| e.into_inner());
        if failures.len() >= MAX_ENTRIES {
            failures.retain(|_, f| now - f.last <= THROTTLE_WINDOW);
            // Only under an attack from thousands of addresses; the user names still count anew.
            if failures.len() >= MAX_ENTRIES {
                failures.clear();
            }
        }
        for key in keys {
            let f = failures.entry(key.clone()).or_insert(Failures {
                count: 0,
                last: now,
            });
            if now - f.last > THROTTLE_WINDOW {
                f.count = 0;
            }
            f.count += 1;
            f.last = now;
        }
    }

    pub fn succeeded(&self, keys: &[String]) {
        let mut failures = self.failures.lock().unwrap_or_else(|e| e.into_inner());
        for key in keys {
            failures.remove(key);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn failures_lock_out_increasingly() {
        let throttle = Throttle::default();
        let keys = ["ip 192.0.2.1".to_owned(), "name admin".to_owned()];
        for _ in 0..4 {
            throttle.failed(&keys, 1000);
        }
        assert_eq!(throttle.wait(&keys, 1000), 0);
        throttle.failed(&keys, 1000);
        assert_eq!(throttle.wait(&keys, 1000), 15);
        assert_eq!(throttle.wait(&keys, 1015), 0);
        throttle.failed(&keys, 1015);
        assert_eq!(throttle.wait(&keys, 1015), 30);
        // Either key locks: another address with the same name.
        let other = ["ip 192.0.2.2".to_owned(), "name admin".to_owned()];
        assert_eq!(throttle.wait(&other, 1015), 30);
        // At most the window, however many failures.
        for _ in 0..20 {
            throttle.failed(&keys, 2000);
        }
        assert_eq!(throttle.wait(&keys, 2000), THROTTLE_WINDOW);
        // A success clears its keys; a quiet window too.
        throttle.succeeded(&keys);
        assert_eq!(throttle.wait(&keys, 2000), 0);
        for _ in 0..6 {
            throttle.failed(&keys, 3000);
        }
        throttle.failed(&keys, 3000 + THROTTLE_WINDOW + 1);
        assert_eq!(throttle.wait(&keys, 3000 + THROTTLE_WINDOW + 1), 0);
    }
}
