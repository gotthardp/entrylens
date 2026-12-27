// SPDX-License-Identifier: MPL-2.0

//! The alarms (DESIGN.md "Alarms"): checked once a minute and after each change, by a task of
//! the server, also with no page open; their state is kept in the `alarms` table, so a restart
//! neither repeats nor misses an e-mail. An alarm's e-mail is stored when it is raised and kept
//! until it is sent, so an unreachable mail server delays it rather than losing it.

use std::future::Future;
use std::time::Duration;

use lettre::message::Mailbox;
use lettre::message::header::ContentType;
use lettre::transport::smtp::authentication::Credentials;
use lettre::{AsyncSmtpTransport, AsyncTransport, Message, Tokio1Executor};
use sqlx::SqlitePool;

use crate::config::{Alarm, Monitoring, SmtpTls};
use crate::db::{self, DOORWAY_ORDER};
use crate::events::Events;
use crate::{occupancy, sensors};

/// One of the two alarms.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Kind {
    /// A room is crowded.
    Occupancy,
    /// A sensor's hardware failed: it reports a fault, or sent no report within the configured
    /// period. An obstructed view is only shown in the web interface.
    Fault,
}

impl Kind {
    /// Its `kind` in the `alarms` table.
    fn key(self) -> &'static str {
        match self {
            Kind::Occupancy => "occupancy",
            Kind::Fault => "fault",
        }
    }
}

/// The state of an alarm, as stored.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct State {
    /// When it was raised; `None` if it is not.
    pub raised: Option<i64>,
    /// While raised: since when its condition has been clear.
    pub clear_since: Option<i64>,
}

/// What a check did to an alarm.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Change {
    Raised,
    Cleared,
}

/// The state of an alarm after a check at `now`, and its change, if any: it is raised when its
/// condition first holds, and cleared once the condition has been clear for `period` seconds.
pub fn step(state: State, condition: bool, now: i64, period: i64) -> (State, Option<Change>) {
    match (state.raised, condition) {
        (None, false) => (State::default(), None),
        (None, true) => (
            State {
                raised: Some(now),
                clear_since: None,
            },
            Some(Change::Raised),
        ),
        (Some(raised), true) => (
            State {
                raised: Some(raised),
                clear_since: None,
            },
            None,
        ),
        (Some(raised), false) => {
            let since = state.clear_since.unwrap_or(now);
            if now - since >= period {
                (State::default(), Some(Change::Cleared))
            } else {
                (
                    State {
                        raised: Some(raised),
                        clear_since: Some(since),
                    },
                    None,
                )
            }
        }
    }
}

/// Descriptions of the bits of a sensor's fault code (firmware DESIGN.md Section 4.4), as on the
/// Configuration page.
fn fault_text(code: i64) -> String {
    (0..8)
        .filter(|bit| code & (1 << bit) != 0)
        .map(|bit| match bit {
            0 => "flash memory or sensor image".to_owned(),
            1 => "distance sensor".to_owned(),
            2 => "NFC tag".to_owned(),
            7 => "restarted by the watchdog".to_owned(),
            _ => format!("unknown fault {}", 1 << bit),
        })
        .collect::<Vec<_>>()
        .join(", ")
}

/// A failed sensor, for the e-mail.
#[derive(sqlx::FromRow)]
struct FailedSensor {
    /// The doorway, "B → A (note)" as the Android app labels it.
    label: String,
    dev_eui: Option<String>,
    fault: i64,
    /// The local time of the last report, if any.
    last_report: Option<String>,
    /// Whether the last report is older than the configured period.
    silent: bool,
}

impl FailedSensor {
    /// "B → A: fault: distance sensor".
    fn line(&self) -> String {
        let mut reasons = Vec::new();
        if self.dev_eui.is_none() {
            reasons.push("no sensor".to_owned());
        } else {
            if self.fault != 0 {
                reasons.push(format!("fault: {}", fault_text(self.fault)));
            }
            match &self.last_report {
                None => reasons.push("no report yet".to_owned()),
                Some(time) if self.silent => reasons.push(format!("no report since {time}")),
                Some(_) => {}
            }
        }
        format!("{}: {}", self.label, reasons.join("; "))
    }
}

/// The alarm check, with the settings it needs.
#[derive(Clone)]
pub struct Checker {
    pub pool: SqlitePool,
    pub limits: Monitoring,
    pub alarm: Alarm,
    /// The site's name, for the e-mails' subject.
    pub title: String,
}

impl Checker {
    /// The crowded rooms at `now`, as e-mail lines ("B: 32 people, threshold 12").
    async fn crowded_rooms(&self, now: i64) -> sqlx::Result<Vec<String>> {
        let occupancy = occupancy::compute(&self.pool, &self.limits, now).await?;
        let rooms = db::list_rooms(&self.pool).await?;
        Ok(occupancy
            .rooms
            .iter()
            .filter(|r| r.crowded)
            .map(|r| {
                let threshold = rooms.iter().find(|room| room.id == r.id);
                let threshold = threshold.and_then(|t| t.threshold).unwrap_or_default();
                format!("{}: {} people, threshold {threshold}", r.name, r.occupancy)
            })
            .collect())
    }

    /// The doorways whose sensor's hardware failed at `now`, as e-mail lines.
    async fn failed_sensors(&self, now: i64) -> sqlx::Result<Vec<String>> {
        let cutoff = sensors::report_cutoff(&self.limits, now);
        let failed: Vec<FailedSensor> = sqlx::query_as(&format!(
            "SELECT IFNULL(ro.name || ' ', '') || '→ ' || ri.name || IFNULL(' (' || d.note || ')', '')
                        AS label,
                    d.dev_eui, d.fault,
                    strftime('%Y-%m-%d %H:%M', d.last_report, 'unixepoch', 'localtime') AS last_report,
                    IFNULL(d.last_report < ?1, 0) AS silent
             FROM doorways d
             JOIN rooms ri ON ri.id = d.inside_room
             LEFT JOIN rooms ro ON ro.id = d.outside_room
             WHERE {}
             ORDER BY {DOORWAY_ORDER}",
            sensors::hardware_failed_sql("?1")
        ))
        .bind(cutoff)
        .fetch_all(&self.pool)
        .await?;
        Ok(failed.iter().map(FailedSensor::line).collect())
    }

    /// Checks both alarms at `now`: raises or clears them, and stores the e-mail of each one
    /// raised (if there are recipients); [`send_pending`] sends it.
    pub async fn check(&self, now: i64) -> sqlx::Result<()> {
        let crowded = self.crowded_rooms(now).await?;
        let failed = self.failed_sensors(now).await?;
        let minutes = |m: u32| i64::from(m) * 60;
        self.check_one(
            Kind::Occupancy,
            &crowded,
            now,
            minutes(self.alarm.occupancy_clear_minutes),
        )
        .await?;
        self.check_one(
            Kind::Fault,
            &failed,
            now,
            minutes(self.alarm.fault_clear_minutes),
        )
        .await
    }

    /// Checks the alarm `kind`, whose condition holds if there are `lines` (the crowded rooms or
    /// the failed sensors).
    async fn check_one(
        &self,
        kind: Kind,
        lines: &[String],
        now: i64,
        period: i64,
    ) -> sqlx::Result<()> {
        // IMMEDIATE, as it reads and then writes: it waits for a report being stored, rather than
        // failing.
        let mut tx = self.pool.begin_with("BEGIN IMMEDIATE").await?;
        let (raised, clear_since, unsent): (Option<i64>, Option<i64>, Option<String>) =
            sqlx::query_as("SELECT raised, clear_since, subject FROM alarms WHERE kind = ?")
                .bind(kind.key())
                .fetch_one(&mut *tx)
                .await?;
        let before = State {
            raised,
            clear_since,
        };
        let (after, change) = step(before, !lines.is_empty(), now, period);
        if after == before {
            return Ok(());
        }
        let name = match kind {
            Kind::Occupancy => "occupancy alarm",
            Kind::Fault => "fault alarm",
        };
        sqlx::query("UPDATE alarms SET raised = ?, clear_since = ? WHERE kind = ?")
            .bind(after.raised)
            .bind(after.clear_since)
            .bind(kind.key())
            .execute(&mut *tx)
            .await?;
        // Raised: its e-mail, if there are recipients. Cleared: an e-mail that could not be sent
        // is out of date, and dropped.
        let email = match change {
            None => None,
            Some(Change::Raised) => {
                tracing::warn!("{name} raised: {}", lines.join("; "));
                if self.alarm.recipients.is_empty() {
                    Some((None, None))
                } else {
                    let time: String = sqlx::query_scalar(
                        "SELECT strftime('%Y-%m-%d %H:%M', ?, 'unixepoch', 'localtime')",
                    )
                    .bind(now)
                    .fetch_one(&mut *tx)
                    .await?;
                    let (subject, body) = self.email(kind, lines, &time);
                    Some((Some(subject), Some(body)))
                }
            }
            Some(Change::Cleared) => {
                tracing::info!("{name} cleared");
                if let Some(subject) = &unsent {
                    tracing::warn!(
                        "{name} cleared before its e-mail was sent: {subject:?} dropped"
                    );
                }
                Some((None, None))
            }
        };
        if let Some((subject, body)) = email {
            sqlx::query("UPDATE alarms SET subject = ?, body = ? WHERE kind = ?")
                .bind(subject)
                .bind(body)
                .bind(kind.key())
                .execute(&mut *tx)
                .await?;
        }
        tx.commit().await
    }

    /// The subject and body of the e-mail announcing the alarm `kind`, raised at the local
    /// `time` for `lines`.
    fn email(&self, kind: Kind, lines: &[String], time: &str) -> (String, String) {
        let n = lines.len();
        let plural = |one: &str, many: &str| {
            if n == 1 {
                one.to_owned()
            } else {
                many.to_owned()
            }
        };
        let (alarm, what, heading) = match kind {
            Kind::Occupancy => (
                "Occupancy alarm",
                format!("{n} crowded {}", plural("room", "rooms")),
                "Crowded rooms",
            ),
            Kind::Fault => (
                "Fault alarm",
                format!("{n} failed {}", plural("sensor", "sensors")),
                "Doorways with a failed sensor",
            ),
        };
        let subject = format!("{}: {alarm}, {what}", self.title);
        let mut body = format!("{alarm} raised at {time}.\n\n{heading}:\n");
        for line in lines {
            body.push_str(&format!("- {line}\n"));
        }
        if let Some(link) = &self.alarm.link {
            body.push_str(&format!("\nMonitoring: {link}\n"));
        }
        (subject, body)
    }
}

/// Sends e-mails.
pub trait Mailer: Send + Sync {
    /// Sends an e-mail to every recipient; the error says why it failed.
    fn send(&self, subject: &str, body: &str) -> impl Future<Output = Result<(), String>> + Send;
}

/// The e-mails over SMTP, as the `[alarm]` settings set it up.
pub struct Smtp {
    transport: AsyncSmtpTransport<Tokio1Executor>,
    from: Mailbox,
    to: Vec<Mailbox>,
}

impl Smtp {
    /// The SMTP transport of the settings; `None` without recipients.
    pub fn new(alarm: &Alarm) -> Result<Option<Self>, String> {
        if alarm.recipients.is_empty() {
            return Ok(None);
        }
        let mailbox = |address: &str| {
            address
                .parse::<Mailbox>()
                .map_err(|e| format!("[alarm]: \"{address}\": {e}"))
        };
        let from = mailbox(alarm.from.as_deref().unwrap_or_default())?;
        let to = alarm
            .recipients
            .iter()
            .map(|r| mailbox(r))
            .collect::<Result<_, _>>()?;
        let host = alarm.smtp_server.as_deref().unwrap_or_default().trim();
        let error = |e: lettre::transport::smtp::Error| format!("[alarm]: {e}");
        let builder = match alarm.smtp_tls {
            SmtpTls::Starttls => {
                AsyncSmtpTransport::<Tokio1Executor>::starttls_relay(host).map_err(error)?
            }
            SmtpTls::Tls => AsyncSmtpTransport::<Tokio1Executor>::relay(host).map_err(error)?,
            SmtpTls::None => AsyncSmtpTransport::<Tokio1Executor>::builder_dangerous(host),
        };
        let builder = match alarm.smtp_port {
            Some(port) => builder.port(port),
            None => builder,
        };
        let builder = match (&alarm.smtp_user, &alarm.smtp_password) {
            (Some(user), Some(password)) => {
                builder.credentials(Credentials::new(user.clone(), password.clone()))
            }
            _ => builder,
        };
        Ok(Some(Self {
            transport: builder
                .timeout(Some(Duration::from_secs(30)))
                // A refused recipient, which lettre logs, must not keep the e-mail from the others.
                .allow_partial_recipients(true)
                .build(),
            from,
            to,
        }))
    }
}

impl Mailer for Smtp {
    async fn send(&self, subject: &str, body: &str) -> Result<(), String> {
        // A Message-ID, which some mail servers do not add; the Date is added by lettre.
        let mut message = Message::builder()
            .from(self.from.clone())
            .subject(subject)
            .message_id(None);
        for to in &self.to {
            message = message.to(to.clone());
        }
        let message = message
            .header(ContentType::TEXT_PLAIN)
            .body(body.to_owned())
            .map_err(|e| e.to_string())?;
        self.transport
            .send(message)
            .await
            .map(|_| ())
            .map_err(|e| e.to_string())
    }
}

/// Sends the e-mails of the raised alarms that are not sent yet; one that fails stays for the
/// next check.
pub async fn send_pending<M: Mailer>(pool: &SqlitePool, mailer: &M) -> sqlx::Result<()> {
    let pending: Vec<(String, String, String)> = sqlx::query_as(
        "SELECT kind, subject, body FROM alarms WHERE subject IS NOT NULL ORDER BY kind",
    )
    .fetch_all(pool)
    .await?;
    for (kind, subject, body) in pending {
        match mailer.send(&subject, &body).await {
            Ok(()) => {
                tracing::info!("{kind} alarm e-mail sent: {subject:?}");
                sqlx::query(
                    "UPDATE alarms SET subject = NULL, body = NULL WHERE kind = ? AND subject = ?",
                )
                .bind(&kind)
                .bind(&subject)
                .execute(pool)
                .await?;
            }
            Err(e) => {
                tracing::error!(
                    "cannot send the {kind} alarm e-mail, trying again in a minute: {e}"
                )
            }
        }
    }
    Ok(())
}

/// Checks the alarms once a minute and after each change, and sends their e-mails, until the
/// server stops.
pub async fn run(checker: Checker, mailer: Option<Smtp>, events: Events) {
    let mut changes = events.changes();
    let mut minute = tokio::time::interval(Duration::from_secs(60));
    loop {
        tokio::select! {
            _ = minute.tick() => {}
            running = changes.next() => if !running { break },
        }
        if let Err(e) = checker.check(crate::now()).await {
            tracing::error!("alarm check failed: {e}");
        }
        if let Some(mailer) = &mailer
            && let Err(e) = send_pending(&checker.pool, mailer).await
        {
            tracing::error!("alarm e-mails failed: {e}");
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn alarms_are_raised_and_cleared() {
        let off = State::default();
        // Raised when the condition first holds.
        assert_eq!(step(off, false, 100, 60), (off, None));
        let on = State {
            raised: Some(100),
            clear_since: None,
        };
        assert_eq!(step(off, true, 100, 60), (on, Some(Change::Raised)));
        assert_eq!(step(on, true, 130, 60), (on, None));
        // Cleared after the condition has been clear for the period.
        let clearing = State {
            raised: Some(100),
            clear_since: Some(200),
        };
        assert_eq!(step(on, false, 200, 60), (clearing, None));
        assert_eq!(step(clearing, false, 259, 60), (clearing, None));
        assert_eq!(step(clearing, false, 260, 60), (off, Some(Change::Cleared)));
        // The condition again restarts the period.
        assert_eq!(step(clearing, true, 250, 60), (on, None));
    }

    #[test]
    fn faults_are_described() {
        assert_eq!(fault_text(0), "");
        assert_eq!(
            fault_text(0x82),
            "distance sensor, restarted by the watchdog"
        );
        assert_eq!(fault_text(0x14), "NFC tag, unknown fault 16");
    }
}
