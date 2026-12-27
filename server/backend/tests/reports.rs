// SPDX-License-Identifier: MPL-2.0

//! Sensor reports: decoding, the session rule, and the passages and derived rows they store,
//! checked against `demo/check.sql`. Run with `TZ=Europe/Prague` (set in `.cargo/config.toml`).

use entrylens::db::{self, DoorwayInput};
use entrylens::occupancy;
use entrylens::reports::{self, Counters, Outcome, Report, Session, View};
use sqlx::SqlitePool;

#[test]
fn counter_payload_is_decoded() {
    let payload = [0, 0, 1, 2, 0, 0, 0, 3, 0x82, 0xa8, 0x13, 0x66];
    assert_eq!(
        Counters::decode(&payload),
        Some(Counters {
            inward: 258,
            outward: 3,
            fault: 0x82,
            view: View(0xa8),
            voltage_mv: Some(4966),
        })
    );
    assert_eq!(
        (View(0xa8).obstructed(), View(0xa8).blind_zones()),
        (true, 40)
    );
    // Bit 6 is unused.
    assert_eq!(
        (View(0x7f).obstructed(), View(0x7f).blind_zones()),
        (false, 63)
    );
    // 0 mV: not measured.
    let payload = [0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0];
    assert_eq!(Counters::decode(&payload).unwrap().voltage_mv, None);
    assert_eq!(Counters::decode(&payload[..11]), None);
    assert_eq!(Counters::decode(&[0; 13]), None);
}

fn session(dev_addr: &str, f_cnt: u32, inward: u32, outward: u32) -> Session {
    Session {
        dev_addr: dev_addr.to_owned(),
        f_cnt,
        inward,
        outward,
    }
}

#[test]
fn reports_continue_or_start_sessions() {
    let stored = session("01A2B3C4", 10, 5, 3);
    let passages = |inbound, outbound, new_session| Outcome::Passages {
        inbound,
        outbound,
        new_session,
    };
    for (report, expected) in [
        (session("01A2B3C4", 11, 7, 3), passages(2, 0, false)),
        (session("01A2B3C4", 11, 5, 3), passages(0, 0, false)),
        (session("01A2B3C4", 10, 7, 3), Outcome::Duplicate),
        // A new DevAddr: a join, even with higher counters.
        (session("05060708", 12, 7, 4), passages(7, 4, true)),
        // The same DevAddr, but a lower frame counter or a lower counter.
        (session("01A2B3C4", 1, 7, 4), passages(7, 4, true)),
        (session("01A2B3C4", 12, 6, 2), passages(6, 2, true)),
    ] {
        assert_eq!(
            reports::outcome(Some(&stored), &report),
            expected,
            "{report:?}"
        );
    }
    assert_eq!(
        reports::outcome(None, &session("01A2B3C4", 1, 7, 4)),
        Outcome::Baseline
    );
    assert_eq!(passages(0, 0, true).passages(), None);
    assert_eq!(passages(0, 1, false).passages(), Some((0, 1)));
}

/// A `daily` row: room (`None` for the total), day, peak, entries (`None` for the total), last
/// entry.
type DailyRow = (Option<i64>, i64, i64, Option<i64>, Option<i64>);

/// Unix time of a local time, e.g. `2026-06-10 10:05`.
async fn local(pool: &SqlitePool, time: &str) -> i64 {
    sqlx::query_scalar("SELECT CAST(strftime('%s', ?, 'utc') AS INTEGER)")
        .bind(time)
        .fetch_one(pool)
        .await
        .unwrap()
}

/// Stores a counter report of `dev_eui` received at the local `time`.
async fn report(
    pool: &SqlitePool,
    time: &str,
    dev_eui: &str,
    session: Session,
) -> Option<reports::Stored> {
    let report = Report {
        dev_eui: dev_eui.to_owned(),
        session,
        fault: 0,
        view: View(0),
        voltage_mv: Some(4950),
    };
    let now = local(pool, time).await;
    reports::store(pool, &report, now).await.unwrap()
}

#[tokio::test]
async fn blind_zones_are_stored_without_counting_as_passages() {
    let pool = db::connect_in_memory().await.unwrap();
    let a = db::create_room(&pool, "A", None).await.unwrap().id;
    let b = db::create_room(&pool, "B", None).await.unwrap().id;
    let input = doorway_with("00000000000000A1", a, None);
    let d = db::create_doorway(&pool, &input).await.unwrap().id;
    let now = local(&pool, "2026-06-10 15:00").await;
    let store = async |f_cnt, inward, view, time| {
        let report = Report {
            dev_eui: "00000000000000A1".to_owned(),
            session: session("0000AAAA", f_cnt, inward, 0),
            fault: 0,
            view: View(view),
            voltage_mv: None,
        };
        reports::store(&pool, &report, time).await.unwrap().unwrap()
    };
    let page = async || {
        let rows = db::passage_page(&pool, d, None, 100).await.unwrap();
        rows.unwrap()
            .iter()
            .map(|p| (p.interval_end, p.inbound, p.blind_zones))
            .collect::<Vec<_>>()
    };

    // Without passages: listed only with blind zones (an obstructed view is none), also from the
    // first report. A repeated frame is not stored.
    store(1, 0, 40, now).await;
    store(2, 0, 0x80, now + 300).await;
    assert_eq!(store(3, 0, 0xbf, now + 600).await.time, None);
    store(3, 0, 0xbf, now + 601).await;
    assert_eq!(page().await, [(now + 600, 0, 63), (now, 0, 40)]);

    // They are no passages: the rooms can change, and nothing is derived.
    let doorway = db::get_doorway(&pool, d).await.unwrap().unwrap();
    assert_eq!((doorway.has_passages, doorway.last_passage), (false, None));
    let input = doorway_with("00000000000000A1", b, None);
    assert!(
        db::update_doorway(&pool, d, &input)
            .await
            .unwrap()
            .is_some()
    );
    let derived: i64 = sqlx::query_scalar(
        "SELECT (SELECT COUNT(*) FROM daily) + (SELECT COUNT(*) FROM occupancy)",
    )
    .fetch_one(&pool)
    .await
    .unwrap();
    assert_eq!(derived, 0);

    // With passages, always stored, at the same time, here with the clock stepped back.
    assert_eq!(store(4, 2, 0, now + 500).await.time, Some(now + 601));
    assert_eq!(page().await[0], (now + 601, 2, 0));
    check_derived_tables(&pool).await;

    // Now it has passages, so it cannot be deleted, and the attempt deletes nothing.
    assert!(db::delete_doorway(&pool, d).await.is_err());
    assert_eq!(page().await.len(), 3);
    // One that has only blind zones can.
    sqlx::raw_sql("DELETE FROM passages WHERE inbound > 0")
        .execute(&pool)
        .await
        .unwrap();
    assert_eq!(page().await.len(), 2);
    assert!(db::delete_doorway(&pool, d).await.unwrap());
}

/// Runs `demo/check.sql`, which fails if the derived tables differ from those recomputed from
/// the passages. Its sqlite3 dot commands are left out.
async fn check_derived_tables(pool: &SqlitePool) {
    let script: String = include_str!("../../demo/check.sql")
        .lines()
        .filter(|line| !line.starts_with('.'))
        .collect::<Vec<_>>()
        .join("\n");
    sqlx::raw_sql(&script).execute(pool).await.unwrap();
}

#[tokio::test]
async fn reports_store_passages_and_derived_rows() {
    let pool = db::connect_in_memory().await.unwrap();
    let a = db::create_room(&pool, "A", Some(4)).await.unwrap().id;
    let b = db::create_room(&pool, "B", None).await.unwrap().id;
    let doorway = |dev_eui: &str, inside, outside| DoorwayInput {
        dev_eui: Some(dev_eui.to_owned()),
        inside_room: inside,
        outside_room: outside,
        note: None,
    };
    // The outside corridor → A, and A → B.
    let to_a = db::create_doorway(&pool, &doorway("00000000000000A1", a, None))
        .await
        .unwrap()
        .id;
    let a_b = doorway("00000000000000B1", b, Some(a));
    let a_b_id = db::create_doorway(&pool, &a_b).await.unwrap().id;
    let (s1, s2) = ("00000000000000A1", "00000000000000B1");

    // Unknown sensor.
    assert_eq!(
        report(
            &pool,
            "2026-06-10 10:00",
            "0000000000000099",
            session("1", 1, 1, 0)
        )
        .await,
        None
    );
    // The first reports set the baselines: counts before them are not passages.
    let stored = report(&pool, "2026-06-10 10:00", s1, session("0000AAAA", 1, 2, 0)).await;
    assert_eq!(stored.unwrap().outcome, Outcome::Baseline);
    assert_eq!(stored.unwrap().time, None);
    report(&pool, "2026-06-10 10:00", s2, session("0000BBBB", 1, 0, 0)).await;
    // 5 enter A; 2 of them go on to B in the same second, so they are timed a second later.
    let stored = report(&pool, "2026-06-10 10:05", s1, session("0000AAAA", 2, 7, 0)).await;
    let ten_five = local(&pool, "2026-06-10 10:05").await;
    assert_eq!(stored.unwrap().time, Some(ten_five));
    let stored = report(&pool, "2026-06-10 10:05", s2, session("0000BBBB", 2, 2, 0)).await;
    assert_eq!(stored.unwrap().time, Some(ten_five + 1));
    let stored = report(&pool, "2026-06-10 10:06", s2, session("0000BBBB", 2, 2, 0)).await;
    assert_eq!(stored.unwrap().outcome, Outcome::Duplicate);
    // One enters A and one leaves it: no change of the occupancy.
    report(&pool, "2026-06-10 10:10", s1, session("0000AAAA", 3, 8, 1)).await;
    // A report without passages stores none.
    let stored = report(&pool, "2026-06-10 11:10", s1, session("0000AAAA", 4, 8, 1)).await;
    assert_eq!(stored.unwrap().time, None);
    // The sensor rejoined and counted one entry in its new session.
    let stored = report(&pool, "2026-06-10 12:00", s1, session("0000CCCC", 1, 1, 0)).await;
    assert!(matches!(
        stored.unwrap().outcome,
        Outcome::Passages {
            new_session: true,
            ..
        }
    ));
    // One leaves B back to A at midnight, which still belongs to the first day; then three leave
    // A to the corridor on the second day.
    report(&pool, "2026-06-11 00:00", s2, session("0000BBBB", 3, 2, 1)).await;
    report(
        &pool,
        "2026-06-11 00:00:30",
        s1,
        session("0000CCCC", 2, 1, 3),
    )
    .await;

    let rows: Vec<(i64, i64, i64)> = sqlx::query_as(
        "SELECT room, timestamp, count FROM occupancy WHERE room = ? ORDER BY timestamp",
    )
    .bind(a)
    .fetch_all(&pool)
    .await
    .unwrap();
    let times = [
        "2026-06-10 10:05",
        "2026-06-10 10:05:01",
        "2026-06-10 10:10",
        "2026-06-10 12:00",
        "2026-06-11 00:00",
        "2026-06-11 00:00:30",
    ];
    let mut expected = Vec::new();
    for (time, count) in times.iter().zip([5, 3, 3, 4, 5, -3]) {
        expected.push((a, local(&pool, time).await, count));
    }
    assert_eq!(rows, expected);
    let day = local(&pool, "2026-06-10 00:00").await;
    let daily: Vec<DailyRow> = sqlx::query_as(
        "SELECT room, day, peak, entries, last_entry FROM daily
         ORDER BY day, IFNULL(room, 0)",
    )
    .fetch_all(&pool)
    .await
    .unwrap();
    let next_day = local(&pool, "2026-06-11 00:00").await;
    assert_eq!(
        daily,
        vec![
            // The total, without entries: at noon 4 people in A and 2 in B.
            (None, day, 6, None, None),
            (Some(a), day, 5, Some(8), Some(next_day)),
            (Some(b), day, 2, Some(2), Some(ten_five + 1)),
            // Only leaving: the peak is that of midnight.
            (None, next_day, 0, None, None),
            (Some(a), next_day, 0, Some(0), None),
        ]
    );
    check_derived_tables(&pool).await;

    // The sensor status of the last report; the voltage when the sensor could not measure it.
    let report = Report {
        dev_eui: s2.to_owned(),
        session: session("0000BBBB", 4, 2, 1),
        fault: 0x82,
        view: View(0x83),
        voltage_mv: None,
    };
    let now = local(&pool, "2026-06-11 00:05").await;
    reports::store(&pool, &report, now).await.unwrap();
    let doorway = db::get_doorway(&pool, a_b_id).await.unwrap().unwrap();
    assert_eq!(
        (doorway.fault, doorway.voltage_mv, doorway.last_report),
        (0x82, None, Some(now))
    );
    assert_eq!(doorway.view_code, 0x83);
    let doorway = db::get_doorway(&pool, to_a).await.unwrap().unwrap();
    assert_eq!(doorway.voltage_mv, Some(4950));

    // A replaced sensor's first report sets the baseline, even with the stored DevAddr. The old
    // sensor's status goes with it; the doorway's last passage stays.
    let last_passage = db::get_doorway(&pool, a_b_id)
        .await
        .unwrap()
        .unwrap()
        .last_passage;
    let doorway = db::update_doorway(&pool, a_b_id, &doorway_with("00000000000000B2", b, Some(a)))
        .await
        .unwrap()
        .unwrap();
    assert_eq!(
        (doorway.fault, doorway.voltage_mv, doorway.last_report),
        (0, None, None)
    );
    assert_eq!(doorway.view_code, 0);
    assert!(last_passage.is_some());
    assert_eq!(doorway.last_passage, last_passage);
    let stored = report_of(&pool, "2026-06-11 00:10", "00000000000000B2", "0000BBBB").await;
    assert_eq!(stored.unwrap().outcome, Outcome::Baseline);
    // The same DevEUI again keeps the session.
    db::update_doorway(&pool, a_b_id, &doorway_with("00000000000000B2", b, Some(a)))
        .await
        .unwrap();
    let stored = report_of(&pool, "2026-06-11 00:15", "00000000000000B2", "0000BBBB").await;
    assert_eq!(stored.unwrap().outcome, Outcome::Duplicate);
}

/// The pages reload at each report: at once they show all of the reports of the same second, whose
/// passages are timed a second apart.
#[tokio::test]
async fn reports_of_the_same_second_count_at_once() {
    let pool = db::connect_in_memory().await.unwrap();
    let a = db::create_room(&pool, "A", Some(4)).await.unwrap().id;
    let b = db::create_room(&pool, "B", None).await.unwrap().id;
    let (s1, s2) = ("00000000000000A1", "00000000000000B1");
    for (dev_eui, outside) in [(s1, None), (s2, Some(b))] {
        db::create_doorway(&pool, &doorway_with(dev_eui, a, outside))
            .await
            .unwrap();
        report(&pool, "2026-06-10 10:00", dev_eui, session("1", 1, 0, 0)).await;
    }
    for dev_eui in [s1, s2] {
        report(&pool, "2026-06-10 10:05", dev_eui, session("1", 2, 3, 0)).await;
    }
    let now = local(&pool, "2026-06-10 10:05").await;
    let o = occupancy::compute(&pool, &Default::default(), now)
        .await
        .unwrap();
    let room = &o.rooms[0];
    assert_eq!((room.occupancy, room.entries, room.crowded), (6, 6, true));
    assert_eq!(o.rooms[1].occupancy, -3);
}

fn doorway_with(dev_eui: &str, inside: i64, outside: Option<i64>) -> DoorwayInput {
    DoorwayInput {
        dev_eui: Some(dev_eui.to_owned()),
        inside_room: inside,
        outside_room: outside,
        note: None,
    }
}

/// A report of frame 5 with 9 passages inward.
async fn report_of(
    pool: &SqlitePool,
    time: &str,
    dev_eui: &str,
    dev_addr: &str,
) -> Option<reports::Stored> {
    report(pool, time, dev_eui, session(dev_addr, 5, 9, 0)).await
}
