// SPDX-License-Identifier: MPL-2.0

//! The alarms against an in-memory database: raised, cleared, and their e-mails sent once.

use std::sync::Mutex;

use entrylens::alarms::{self, Checker, Mailer};
use entrylens::config::{Alarm, Monitoring, SmtpTls};
use entrylens::db::{self, DoorwayInput};
use sqlx::SqlitePool;
use tokio::io::{AsyncBufReadExt, AsyncWriteExt, BufReader};
use tokio::net::TcpListener;
use tokio::task::JoinHandle;

/// Records the e-mails, or fails to send them.
#[derive(Default)]
struct Recorder {
    sent: Mutex<Vec<(String, String)>>,
    failing: bool,
}

impl Mailer for Recorder {
    async fn send(&self, subject: &str, body: &str) -> Result<(), String> {
        if self.failing {
            return Err("connection refused".to_owned());
        }
        let mut sent = self.sent.lock().unwrap();
        sent.push((subject.to_owned(), body.to_owned()));
        Ok(())
    }
}

impl Recorder {
    fn take(&self) -> Vec<(String, String)> {
        std::mem::take(&mut self.sent.lock().unwrap())
    }
}

/// Unix time of a local time ("YYYY-MM-DD HH:MM").
async fn local(pool: &SqlitePool, time: &str) -> i64 {
    sqlx::query_scalar("SELECT CAST(strftime('%s', ?, 'utc') AS INTEGER)")
        .bind(time)
        .fetch_one(pool)
        .await
        .unwrap()
}

fn checker(pool: &SqlitePool, recipients: &[&str]) -> Checker {
    Checker {
        pool: pool.clone(),
        limits: Monitoring::default(),
        alarm: Alarm {
            recipients: recipients.iter().map(|r| r.to_string()).collect(),
            link: Some("https://entrylens.test/".to_owned()),
            ..Alarm::default()
        },
        title: "Nasi Nemci".to_owned(),
    }
}

/// The stored state of the alarm `kind`: raised, clear since, the unsent e-mail's subject.
async fn state(pool: &SqlitePool, kind: &str) -> (Option<i64>, Option<i64>, Option<String>) {
    sqlx::query_as("SELECT raised, clear_since, subject FROM alarms WHERE kind = ?")
        .bind(kind)
        .fetch_one(pool)
        .await
        .unwrap()
}

/// Room A (threshold 2) with a doorway from the outside corridor, whose sensor reported at
/// `reported`.
async fn layout(pool: &SqlitePool, reported: i64) -> (i64, i64) {
    let a = db::create_room(pool, "A", Some(2)).await.unwrap().id;
    let input = DoorwayInput {
        dev_eui: Some("AC1F09FFFE0A0001".to_owned()),
        inside_room: a,
        outside_room: None,
        note: None,
    };
    let d = db::create_doorway(pool, &input).await.unwrap().id;
    sqlx::query("UPDATE doorways SET last_report = ? WHERE id = ?")
        .bind(reported)
        .bind(d)
        .execute(pool)
        .await
        .unwrap();
    (a, d)
}

async fn occupancy(pool: &SqlitePool, room: i64, time: i64, count: i64) {
    sqlx::query("INSERT INTO occupancy (room, timestamp, count) VALUES (?, ?, ?)")
        .bind(room)
        .bind(time)
        .bind(count)
        .execute(pool)
        .await
        .unwrap();
}

#[tokio::test]
async fn occupancy_alarm_is_raised_once_and_cleared_after_the_period() {
    let pool = db::connect_in_memory().await.unwrap();
    let now = local(&pool, "2026-06-10 12:00").await;
    let (a, _) = layout(&pool, now).await;
    let checker = checker(&pool, &["staff@museum.test"]);
    let mailer = Recorder::default();

    checker.check(now).await.unwrap();
    assert_eq!(state(&pool, "occupancy").await, (None, None, None));

    // A is crowded: raised, with its e-mail, sent once.
    occupancy(&pool, a, now + 60, 3).await;
    checker.check(now + 60).await.unwrap();
    assert_eq!(state(&pool, "occupancy").await.0, Some(now + 60));
    alarms::send_pending(&pool, &mailer).await.unwrap();
    let sent = mailer.take();
    assert_eq!(sent.len(), 1);
    assert_eq!(sent[0].0, "Nasi Nemci: Occupancy alarm, 1 crowded room");
    assert_eq!(
        sent[0].1,
        "Occupancy alarm raised at 2026-06-10 12:01.\n\nCrowded rooms:\n\
         - A: 3 people, threshold 2\n\nMonitoring: https://entrylens.test/\n"
    );
    // Neither a later check nor a restart (a new checker) sends it again.
    checker.check(now + 120).await.unwrap();
    self::checker(&pool, &["staff@museum.test"])
        .check(now + 180)
        .await
        .unwrap();
    alarms::send_pending(&pool, &mailer).await.unwrap();
    assert!(mailer.take().is_empty());

    // Clear for an hour, crowded again in between: the hour starts anew.
    occupancy(&pool, a, now + 600, 2).await;
    checker.check(now + 600).await.unwrap();
    assert_eq!(
        state(&pool, "occupancy").await,
        (Some(now + 60), Some(now + 600), None)
    );
    occupancy(&pool, a, now + 1200, 3).await;
    checker.check(now + 1200).await.unwrap();
    assert_eq!(state(&pool, "occupancy").await.1, None);
    occupancy(&pool, a, now + 1800, 0).await;
    checker.check(now + 1800).await.unwrap();
    checker.check(now + 1800 + 3599).await.unwrap();
    assert_eq!(state(&pool, "occupancy").await.0, Some(now + 60));
    checker.check(now + 1800 + 3600).await.unwrap();
    assert_eq!(state(&pool, "occupancy").await, (None, None, None));
    // No e-mail when it clears.
    alarms::send_pending(&pool, &mailer).await.unwrap();
    assert!(mailer.take().is_empty());
}

#[tokio::test]
async fn fault_alarm_names_the_failed_sensors() {
    let pool = db::connect_in_memory().await.unwrap();
    let now = local(&pool, "2026-06-10 12:00").await;
    let (a, d) = layout(&pool, now).await;
    let checker = checker(&pool, &["staff@museum.test"]);
    let mailer = Recorder::default();
    checker.check(now).await.unwrap();
    assert_eq!(state(&pool, "fault").await.0, None);

    // A fault, a sensor silent for 7 hours (with a note), and a doorway without a sensor.
    sqlx::query("UPDATE doorways SET fault = 2 WHERE id = ?")
        .bind(d)
        .execute(&pool)
        .await
        .unwrap();
    let b = db::create_room(&pool, "B", None).await.unwrap().id;
    for (dev_eui, note) in [(Some("AC1F09FFFE0A0002"), Some("north door")), (None, None)] {
        let input = DoorwayInput {
            dev_eui: dev_eui.map(str::to_owned),
            inside_room: b,
            outside_room: Some(a),
            note: note.map(str::to_owned),
        };
        let id = db::create_doorway(&pool, &input).await.unwrap().id;
        sqlx::query("UPDATE doorways SET last_report = ? WHERE id = ? AND dev_eui IS NOT NULL")
            .bind(now - 7 * 3600)
            .bind(id)
            .execute(&pool)
            .await
            .unwrap();
    }
    checker.check(now).await.unwrap();
    alarms::send_pending(&pool, &mailer).await.unwrap();
    let sent = mailer.take();
    assert_eq!(sent[0].0, "Nasi Nemci: Fault alarm, 3 failed sensors");
    assert_eq!(
        sent[0].1,
        "Fault alarm raised at 2026-06-10 12:00.\n\nDoorways with a failed sensor:\n\
         - → A: fault: distance sensor\n\
         - A → B: no sensor\n\
         - A → B (north door): no report since 2026-06-10 05:00\n\
         \nMonitoring: https://entrylens.test/\n"
    );
}

#[tokio::test]
async fn an_obstructed_view_neither_raises_nor_holds_the_fault_alarm() {
    let pool = db::connect_in_memory().await.unwrap();
    let now = local(&pool, "2026-06-10 12:00").await;
    let (_, d) = layout(&pool, now).await;
    let checker = checker(&pool, &["staff@museum.test"]);
    let mailer = Recorder::default();
    let report = |fault: i64, view_code: i64| {
        sqlx::query("UPDATE doorways SET fault = ?, view_code = ? WHERE id = ?")
            .bind(fault)
            .bind(view_code)
            .bind(d)
            .execute(&pool)
    };

    // Obstructed, with every zone blind: only the web interface shows it.
    report(0, 0xbf).await.unwrap();
    checker.check(now).await.unwrap();
    assert_eq!(state(&pool, "fault").await, (None, None, None));
    let limits = Monitoring::default();
    let shown = entrylens::occupancy::compute(&pool, &limits, now).await;
    assert_eq!(shown.unwrap().failed_sensors, 1);
    // Blind zones alone are only logged.
    report(0, 0x3f).await.unwrap();
    let shown = entrylens::occupancy::compute(&pool, &limits, now).await;
    assert_eq!(shown.unwrap().failed_sensors, 0);

    // With a hardware fault, the e-mail names only that.
    report(2, 0x80).await.unwrap();
    checker.check(now).await.unwrap();
    alarms::send_pending(&pool, &mailer).await.unwrap();
    let sent = mailer.take();
    assert_eq!(sent.len(), 1);
    assert!(
        sent[0].1.contains("- → A: fault: distance sensor\n"),
        "{}",
        sent[0].1
    );

    // The hardware works again: the alarm clears after the period, still obstructed.
    report(0, 0x80).await.unwrap();
    checker.check(now + 60).await.unwrap();
    assert_eq!(
        state(&pool, "fault").await,
        (Some(now), Some(now + 60), None)
    );
    checker.check(now + 60 + 3600).await.unwrap();
    assert_eq!(state(&pool, "fault").await, (None, None, None));
}

#[tokio::test]
async fn unsent_emails_are_retried_until_the_alarm_clears() {
    let pool = db::connect_in_memory().await.unwrap();
    let now = local(&pool, "2026-06-10 12:00").await;
    let (a, _) = layout(&pool, now).await;
    let checker = checker(&pool, &["staff@museum.test"]);
    let failing = Recorder {
        failing: true,
        ..Recorder::default()
    };

    occupancy(&pool, a, now, 3).await;
    checker.check(now).await.unwrap();
    alarms::send_pending(&pool, &failing).await.unwrap();
    alarms::send_pending(&pool, &failing).await.unwrap();
    let subject = Some("Nasi Nemci: Occupancy alarm, 1 crowded room".to_owned());
    assert_eq!(state(&pool, "occupancy").await.2, subject);

    // Once the mail server answers, it is sent.
    let mailer = Recorder::default();
    alarms::send_pending(&pool, &mailer).await.unwrap();
    assert_eq!(mailer.take().len(), 1);
    assert_eq!(state(&pool, "occupancy").await.2, None);

    // One still unsent when the alarm clears is out of date, and dropped.
    occupancy(&pool, a, now + 60, 0).await;
    checker.check(now + 60).await.unwrap();
    checker.check(now + 60 + 3600).await.unwrap();
    occupancy(&pool, a, now + 7200, 3).await;
    checker.check(now + 7200).await.unwrap();
    alarms::send_pending(&pool, &failing).await.unwrap();
    occupancy(&pool, a, now + 7260, 0).await;
    checker.check(now + 7260).await.unwrap();
    checker.check(now + 7260 + 3600).await.unwrap();
    assert_eq!(state(&pool, "occupancy").await, (None, None, None));
    alarms::send_pending(&pool, &mailer).await.unwrap();
    assert!(mailer.take().is_empty());
}

#[tokio::test]
async fn without_recipients_no_email_is_kept() {
    let pool = db::connect_in_memory().await.unwrap();
    let now = local(&pool, "2026-06-10 12:00").await;
    let (a, _) = layout(&pool, now).await;
    occupancy(&pool, a, now, 3).await;
    checker(&pool, &[]).check(now).await.unwrap();
    assert_eq!(state(&pool, "occupancy").await, (Some(now), None, None));
}

/// The settings for e-mails to `recipients` over SMTP, and a minimal server for one connection: it
/// refuses the recipient `refused` and returns what it received.
async fn smtp_server(recipients: &[&str], refused: &'static str) -> (Alarm, JoinHandle<String>) {
    let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let port = listener.local_addr().unwrap().port();
    let server = tokio::spawn(async move {
        let (socket, _) = listener.accept().await.unwrap();
        let (reader, mut writer) = socket.into_split();
        let mut lines = BufReader::new(reader).lines();
        writer.write_all(b"220 test ESMTP\r\n").await.unwrap();
        let (mut received, mut data) = (String::new(), false);
        while let Some(line) = lines.next_line().await.unwrap() {
            received.push_str(&line);
            received.push('\n');
            let command = line.to_ascii_uppercase();
            let reply = match () {
                _ if data && line == "." => {
                    data = false;
                    "250 queued"
                }
                _ if data => continue,
                _ if command.starts_with("DATA") => {
                    data = true;
                    "354 go on"
                }
                _ if line == format!("RCPT TO:<{refused}>") => "550 no such user",
                _ if command.starts_with("QUIT") => "221 bye",
                _ => "250 ok",
            };
            writer
                .write_all(format!("{reply}\r\n").as_bytes())
                .await
                .unwrap();
            if reply.starts_with("221") {
                break;
            }
        }
        received
    });
    let alarm = Alarm {
        recipients: recipients.iter().map(|&r| r.to_owned()).collect(),
        from: Some("Entrylens <entrylens@museum.test>".to_owned()),
        smtp_server: Some("127.0.0.1".to_owned()),
        smtp_port: Some(port),
        smtp_tls: SmtpTls::None,
        ..Alarm::default()
    };
    (alarm, server)
}

#[tokio::test]
async fn emails_go_over_smtp() {
    let (alarm, server) = smtp_server(&["staff@museum.test", "it@museum.test"], "").await;
    let smtp = alarms::Smtp::new(&alarm).unwrap().unwrap();
    smtp.send("Nasi Nemci: Fault alarm", "Fault alarm raised.\n")
        .await
        .unwrap();
    let received = server.await.unwrap();
    for expected in [
        "MAIL FROM:<entrylens@museum.test>",
        "RCPT TO:<staff@museum.test>",
        "RCPT TO:<it@museum.test>",
        "Subject: Nasi Nemci: Fault alarm",
        "Content-Type: text/plain; charset=utf-8",
        "Fault alarm raised.",
    ] {
        assert!(received.contains(expected), "{expected}: {received}");
    }
    // Without recipients, no transport.
    assert!(alarms::Smtp::new(&Alarm::default()).unwrap().is_none());
}

/// A recipient that the mail server refuses, such as one who has left, does not stop the e-mail to
/// the others; without any other it fails, so it is tried again.
#[tokio::test]
async fn a_refused_recipient_does_not_stop_the_others() {
    let left = "left@museum.test";
    for (recipients, sent) in [(&["staff@museum.test", left][..], true), (&[left], false)] {
        let (alarm, server) = smtp_server(recipients, left).await;
        let smtp = alarms::Smtp::new(&alarm).unwrap().unwrap();
        let result = smtp.send("Fault alarm", "Fault alarm raised.\n").await;
        assert_eq!(result.is_ok(), sent, "{recipients:?}: {result:?}");
        let received = server.await.unwrap();
        assert_eq!(received.contains("Subject: Fault alarm"), sent);
    }
}

/// A check during a report being stored, on another connection, waits for it.
#[tokio::test]
async fn a_check_waits_for_a_report_being_stored() {
    let path = std::env::temp_dir().join(format!("entrylens-alarms-{}.db", std::process::id()));
    let pool = db::connect(&path).await.unwrap();
    let now = local(&pool, "2026-10-15 12:00").await;
    layout(&pool, now - 24 * 3600).await; // its sensor is silent, so the check raises the alarm

    let mut report = pool.begin_with("BEGIN IMMEDIATE").await.unwrap();
    sqlx::query("UPDATE doorways SET voltage_mv = 5000")
        .execute(&mut *report)
        .await
        .unwrap();
    let checker = checker(&pool, &[]);
    let check = tokio::spawn(async move { checker.check(now).await });
    tokio::time::sleep(std::time::Duration::from_millis(300)).await;
    assert!(!check.is_finished());
    report.commit().await.unwrap();
    let result = check.await.unwrap();
    let raised = state(&pool, "fault").await.0;

    pool.close().await;
    for suffix in ["", "-wal", "-shm"] {
        let _ = std::fs::remove_file(format!("{}{suffix}", path.display()));
    }
    result.unwrap();
    assert_eq!(raised, Some(now));
}
