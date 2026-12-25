// SPDX-License-Identifier: MPL-2.0

//! Server configuration, read from a TOML file.

use std::net::{IpAddr, SocketAddr};
use std::path::PathBuf;

use serde::Deserialize;

/// Configuration file used when `ENTRYLENS_CONFIG` is not set.
pub const DEFAULT_PATH: &str = "/etc/entrylens.toml";

#[derive(Debug, Deserialize)]
#[serde(default, deny_unknown_fields)]
pub struct Config {
    /// Address and port of the HTTP server.
    pub listen: SocketAddr,
    /// Path of the SQLite database file.
    pub database: PathBuf,
    /// Name of the site, shown in the web interface.
    pub title: String,
    /// When a doorway's sensor is highlighted, and when it counts as failed.
    pub monitoring: Monitoring,
    /// ChirpStack's HTTP integration, which sends the sensor reports.
    pub chirpstack: Chirpstack,
    /// The web interface's cookies, the reverse proxy and the login sessions.
    pub http: Http,
    /// The alarms and their e-mails.
    pub alarm: Alarm,
}

/// How an e-mail goes to the SMTP server.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum SmtpTls {
    /// Plain text upgraded to TLS (port 587).
    #[default]
    Starttls,
    /// TLS from the start (port 465).
    Tls,
    /// No encryption, only to a relay on the same host or network (port 25).
    None,
}

/// The alarms (DESIGN.md "Alarms") and their e-mails.
#[derive(Debug, Clone, Deserialize)]
#[serde(default, deny_unknown_fields)]
pub struct Alarm {
    /// Who gets the e-mails; none if empty.
    pub recipients: Vec<String>,
    /// Sender of the e-mails, e.g. `"Entrylens <entrylens@example.org>"`.
    pub from: Option<String>,
    /// Host name of the SMTP server.
    pub smtp_server: Option<String>,
    /// Its port; by default that of `smtp_tls`.
    pub smtp_port: Option<u16>,
    pub smtp_tls: SmtpTls,
    /// Login at the SMTP server, if it needs one.
    pub smtp_user: Option<String>,
    pub smtp_password: Option<String>,
    /// Address of the web interface, linked from the e-mails, e.g. `"https://entrylens.example.org/"`;
    /// needed with recipients.
    pub link: Option<String>,
    /// Minutes for which every room's occupancy must stay at or below its threshold before the
    /// occupancy alarm clears.
    pub occupancy_clear_minutes: u32,
    /// Minutes for which every sensor must report without a fault before the fault alarm clears.
    pub fault_clear_minutes: u32,
}

impl Default for Alarm {
    fn default() -> Self {
        Self {
            recipients: Vec::new(),
            from: None,
            smtp_server: None,
            smtp_port: None,
            smtp_tls: SmtpTls::default(),
            smtp_user: None,
            smtp_password: None,
            link: None,
            occupancy_clear_minutes: 60,
            fault_clear_minutes: 60,
        }
    }
}

impl Alarm {
    /// Checks the settings: with recipients, the sender, the SMTP server and the link are needed,
    /// and every address must be valid.
    fn check(&self) -> Result<(), String> {
        let error = |text: &str| Err(format!("[alarm]: {text}"));
        if self.occupancy_clear_minutes == 0 || self.fault_clear_minutes == 0 {
            return error("the minutes must be at least 1");
        }
        if self.recipients.is_empty() {
            return Ok(());
        }
        let Some(from) = &self.from else {
            return error("from is needed with recipients");
        };
        if self
            .smtp_server
            .as_deref()
            .is_none_or(|s| s.trim().is_empty())
        {
            return error("smtp_server is needed with recipients");
        }
        if self.link.as_deref().is_none_or(|l| l.trim().is_empty()) {
            return error("link is needed with recipients");
        }
        if self.smtp_user.is_some() != self.smtp_password.is_some() {
            return error("smtp_user and smtp_password go together");
        }
        for address in self.recipients.iter().chain([from]) {
            if address.parse::<lettre::message::Mailbox>().is_err() {
                // Not quoted: a secret may have been put there by mistake
                return error("from or one of the recipients is not an e-mail address");
            }
        }
        Ok(())
    }
}

/// Shortest accepted ChirpStack token: 32 characters, e.g. 16 random bytes in hexadecimal.
pub const MIN_TOKEN_LEN: usize = 32;

/// ChirpStack's HTTP integration.
#[derive(Debug, Clone, Default, Deserialize)]
#[serde(default, deny_unknown_fields)]
pub struct Chirpstack {
    /// Secret that ChirpStack sends with each event (`Authorization: Bearer <token>`); without
    /// one, every event is refused.
    pub token: Option<String>,
    /// The only addresses that may send events; empty for any.
    pub allow: Vec<IpAddr>,
}

/// The web interface's cookies, the reverse proxy and the login sessions.
#[derive(Debug, Clone, Deserialize)]
#[serde(default, deny_unknown_fields)]
pub struct Http {
    /// Whether the session cookie is sent over HTTPS only (and HSTS is sent); off only for plain
    /// HTTP, in development.
    pub secure_cookies: bool,
    /// Address of the reverse proxy: only its `X-Forwarded-For` header gives the client's
    /// address, for the login throttling, the log and the ChirpStack allow list. By default the
    /// proxy on the same host.
    pub trusted_proxy: Option<IpAddr>,
    /// Days after which an unused login session ends.
    pub session_idle_days: u32,
    /// Days after which every login session ends.
    pub session_max_days: u32,
}

impl Default for Http {
    fn default() -> Self {
        Self {
            secure_cookies: true,
            trusted_proxy: Some(IpAddr::from([127, 0, 0, 1])),
            session_idle_days: 14,
            session_max_days: 90,
        }
    }
}

/// Limits of the sensor status; a doorway beyond any of them is highlighted on the Configuration
/// page. One without a report for `no_report_hours` also counts as failed, in the Monitoring
/// warnings and the fault alarm.
#[derive(Debug, Clone, Deserialize)]
#[serde(default, deny_unknown_fields)]
pub struct Monitoring {
    /// Hours without a detected passage.
    pub no_passage_hours: u32,
    /// Hours without a sensor report.
    pub no_report_hours: u32,
    /// Lowest acceptable input voltage of the sensors, in volts.
    pub min_voltage: f64,
    /// The released firmware version, which the sensors should run; `None` if unknown. Not a
    /// setting: read from the downloads at start-up ([`crate::sensors::released_firmware`]).
    #[serde(skip)]
    pub firmware: Option<String>,
}

impl Default for Monitoring {
    fn default() -> Self {
        Self {
            no_passage_hours: 24,
            no_report_hours: 6,
            min_voltage: 4.5,
            firmware: None,
        }
    }
}

impl Default for Config {
    fn default() -> Self {
        Self {
            // Behind the reverse proxy, on the same host.
            listen: SocketAddr::from(([127, 0, 0, 1], 8080)),
            database: PathBuf::from("/var/lib/entrylens/entrylens.db"),
            title: "Entrylens".to_owned(),
            monitoring: Monitoring::default(),
            chirpstack: Chirpstack::default(),
            http: Http::default(),
            alarm: Alarm::default(),
        }
    }
}

impl Config {
    /// Loads the configuration from `ENTRYLENS_CONFIG`, or from [`DEFAULT_PATH`]. A missing
    /// default file means all defaults; a missing file named by `ENTRYLENS_CONFIG` is an error.
    pub fn load() -> Result<Self, String> {
        match std::env::var("ENTRYLENS_CONFIG") {
            Ok(path) => Self::read(&path, true),
            Err(_) => Self::read(DEFAULT_PATH, false),
        }
    }

    /// Reads the configuration file `path`; if it is missing and not `explicit`ly named, the
    /// defaults.
    fn read(path: &str, explicit: bool) -> Result<Self, String> {
        match std::fs::read_to_string(path) {
            Ok(text) => Self::parse(&text).map_err(|e| format!("{path}: {e}")),
            Err(e) if e.kind() == std::io::ErrorKind::NotFound && !explicit => {
                tracing::info!("{path} not found, using defaults");
                Ok(Self::default())
            }
            Err(e) => Err(format!("cannot read {path}: {e}")),
        }
    }

    pub fn parse(text: &str) -> Result<Self, String> {
        let config: Self = toml::from_str(text).map_err(|e| describe(text, &e))?;
        let m = &config.monitoring;
        if m.no_passage_hours == 0 || m.no_report_hours == 0 {
            return Err("[monitoring]: the hours must be at least 1".to_owned());
        }
        if !(m.min_voltage.is_finite() && m.min_voltage > 0.0) {
            return Err("[monitoring]: min_voltage must be a positive number of volts".to_owned());
        }
        if config
            .chirpstack
            .token
            .as_ref()
            .is_some_and(|t| t.trim().chars().count() < MIN_TOKEN_LEN)
        {
            return Err(format!(
                "[chirpstack]: the token must have at least {MIN_TOKEN_LEN} characters"
            ));
        }
        let h = &config.http;
        if h.session_idle_days == 0 || h.session_max_days < h.session_idle_days {
            return Err(
                "[http]: session_idle_days must be at least 1, session_max_days at least as many"
                    .to_owned(),
            );
        }
        config.alarm.check()?;
        Ok(config)
    }
}

/// The error with its line number, but unlike its own text without the line and the wrong value:
/// it goes to the log, and they may be the token or the password, also in a wrong place.
fn describe(text: &str, error: &toml::de::Error) -> String {
    let message = error.message();
    let message = match message.rsplit_once(", expected ") {
        Some((found, _)) if found.starts_with("unknown field") && is_key(found) => {
            message.to_owned()
        }
        Some((_, expected)) => format!("wrong key or value, expected {expected}"),
        None => message.to_owned(),
    };
    let Some(span) = error.span() else {
        return message;
    };
    let line = text
        .bytes()
        .take(span.start)
        .filter(|b| *b == b'\n')
        .count();
    let content = text.lines().nth(line).unwrap_or_default();
    let message = if content.contains("token") || content.contains("password") {
        "not valid (not quoted here, as it may hold a secret)".to_owned()
    } else {
        message
    };
    format!("line {}: {message}", line + 1)
}

/// Whether "unknown field `name`" names what looks like a key of ours, and not a secret.
fn is_key(found: &str) -> bool {
    found
        .split('`')
        .nth(1)
        .is_some_and(|name| name.bytes().all(|b| b.is_ascii_lowercase() || b == b'_'))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn errors_name_the_line_but_never_a_secret() {
        for line in [
            "token = \"5ec2e7",          // no closing quote
            "token = 5ec2e7",            // no quotes
            "token = \"5ec2e7\" x",      // text after it
            "token \"5ec2e7\"",          // no equals sign
            "token = [\"5ec2e7\"]",      // not a text
            "smtp_password = 5270727",   // a number
            "smtp_pasword = \"5ec2e7\"", // misspelled
        ] {
            let section = if line.starts_with("token") {
                "chirpstack"
            } else {
                "alarm"
            };
            let error = Config::parse(&format!("# A comment\n[{section}]\n{line}\n")).unwrap_err();
            assert!(error.starts_with("line 3: "), "{line}: {error}");
            assert!(
                !error.contains("5ec2e7") && !error.contains("5270727"),
                "{line}: {error}"
            );
        }
        // A secret in a wrong place
        for text in [
            "chirpstack = \"5ec2e7\"",
            "[chirpstack]\nallow = \"5ec2e7\"",
            "[chirpstack]\nallow = [\"5ec2e7\"]",
            "[alarm]\nsmtp_port = \"5ec2e7, expected x\"",
            "[alarm]\nsmtp_tls = \"5ec2e7\"",
            "[alarm]\nsmtp_user = 5270727",
            "[chirpstack]\n5ec2e7 = \"x\"",
            "[chirpstack]\n5ec2e7",
            "[alarm]\nrecipients = [\"a@b.example\"]\nfrom = \"5ec2e7\"\nsmtp_server = \"x\"\nlink = \"x\"",
        ] {
            let error = Config::parse(text).unwrap_err();
            assert!(
                !error.contains("5ec2e7") && !error.contains("5270727"),
                "{text}: {error}"
            );
        }
        let error = Config::parse("[http]\nsession_idle_days = \"x\"").unwrap_err();
        assert!(
            error.starts_with("line 2: wrong key or value, expected"),
            "{error}"
        );
        let error = Config::parse("[alarm]\nsmtp_pasword = \"x\"").unwrap_err();
        assert!(error.contains("unknown field `smtp_pasword`"), "{error}");
    }

    #[test]
    fn empty_file_gives_defaults() {
        let config = Config::parse("").unwrap();
        assert_eq!(config.listen.port(), 8080);
        assert_eq!(
            config.database,
            PathBuf::from("/var/lib/entrylens/entrylens.db")
        );
    }

    /// The settings file of the package has the defaults written out, except for the SMTP server.
    #[test]
    fn installed_file_has_the_defaults() {
        let text = include_str!("../../../deploy/entrylens.toml");
        let mut defaults = Config::default();
        defaults.alarm.smtp_server = Some("127.0.0.1".to_owned());
        defaults.alarm.smtp_tls = SmtpTls::None;
        let installed = Config::parse(text).unwrap();
        assert_eq!(format!("{installed:?}"), format!("{defaults:?}"));
    }

    #[test]
    fn keys_are_read() {
        let config = Config::parse(
            "listen = \"127.0.0.1:9000\"\ndatabase = \"x.db\"\ntitle = \"Nasi Nemci\"",
        )
        .unwrap();
        assert_eq!(config.listen, "127.0.0.1:9000".parse().unwrap());
        assert_eq!(config.database, PathBuf::from("x.db"));
        assert_eq!(config.title, "Nasi Nemci");
        assert_eq!(config.monitoring.no_passage_hours, 24);
    }

    #[test]
    fn monitoring_limits_are_read() {
        let config = Config::parse("[monitoring]\nno_report_hours = 2\nmin_voltage = 4.2").unwrap();
        assert_eq!(config.monitoring.no_passage_hours, 24);
        assert_eq!(config.monitoring.no_report_hours, 2);
        assert_eq!(config.monitoring.min_voltage, 4.2);
        assert!(Config::parse("[monitoring]\nno_signal = 1").is_err());
        assert!(Config::parse("[monitoring]\nno_report_hours = 0").is_err());
        assert!(Config::parse("[monitoring]\nmin_voltage = -1.0").is_err());
    }

    #[test]
    fn chirpstack_settings_are_read() {
        assert_eq!(Config::parse("").unwrap().chirpstack.token, None);
        let token = "0123456789abcdef0123456789abcdef";
        let text = format!("[chirpstack]\ntoken = \"{token}\"\nallow = [\"10.0.0.5\", \"::1\"]");
        let config = Config::parse(&text).unwrap();
        assert_eq!(config.chirpstack.token.as_deref(), Some(token));
        assert_eq!(config.chirpstack.allow.len(), 2);
        // Too short, not an address, unknown key.
        assert!(Config::parse("[chirpstack]\ntoken = \"secret\"").is_err());
        assert!(Config::parse("[chirpstack]\nallow = [\"chirpstack\"]").is_err());
        assert!(Config::parse("[chirpstack]\nurl = \"x\"").is_err());
    }

    #[test]
    fn http_settings_are_read() {
        let http = Config::parse("").unwrap().http;
        assert!(http.secure_cookies);
        assert_eq!(http.trusted_proxy, Some("127.0.0.1".parse().unwrap()));
        assert_eq!((http.session_idle_days, http.session_max_days), (14, 90));
        let text = "[http]\nsecure_cookies = false\ntrusted_proxy = \"::1\"";
        let http = Config::parse(text).unwrap().http;
        assert!(!http.secure_cookies);
        assert_eq!(http.trusted_proxy, Some("::1".parse().unwrap()));
        assert!(Config::parse("[http]\nsession_idle_days = 0").is_err());
        assert!(Config::parse("[http]\nsession_idle_days = 30\nsession_max_days = 20").is_err());
    }

    #[test]
    fn alarm_settings_are_read() {
        let alarm = Config::parse("").unwrap().alarm;
        assert!(alarm.recipients.is_empty());
        assert_eq!(alarm.smtp_tls, SmtpTls::Starttls);
        assert_eq!(
            (alarm.occupancy_clear_minutes, alarm.fault_clear_minutes),
            (60, 60)
        );
        let text = "[alarm]\nrecipients = [\"a@example.org\", \"B <b@example.org>\"]\n\
                    from = \"Entrylens <entrylens@example.org>\"\nsmtp_server = \"smtp.example.org\"\n\
                    link = \"https://entrylens.example.org/\"\n\
                    smtp_tls = \"tls\"\nsmtp_user = \"u\"\nsmtp_password = \"p\"\n\
                    fault_clear_minutes = 30";
        let alarm = Config::parse(text).unwrap().alarm;
        assert_eq!(alarm.recipients.len(), 2);
        assert_eq!(alarm.smtp_tls, SmtpTls::Tls);
        assert_eq!(alarm.fault_clear_minutes, 30);
        // Recipients need a sender, a server and the link; addresses must be valid.
        assert!(Config::parse("[alarm]\nrecipients = [\"a@example.org\"]").is_err());
        let no_link = "[alarm]\nrecipients = [\"a@example.org\"]\nfrom = \"e@example.org\"\n\
                       smtp_server = \"smtp\"";
        assert!(Config::parse(no_link).is_err());
        let server = "from = \"e@example.org\"\nsmtp_server = \"smtp\"\nlink = \"https://e/\"";
        assert!(
            Config::parse(&format!(
                "[alarm]\nrecipients = [\"a@example.org\"]\n{server}"
            ))
            .is_ok()
        );
        assert!(
            Config::parse(&format!(
                "[alarm]\nrecipients = [\"not an address\"]\n{server}"
            ))
            .is_err()
        );
        assert!(
            Config::parse(&format!(
                "[alarm]\nrecipients = [\"a@example.org\"]\n{server}\nsmtp_user = \"u\""
            ))
            .is_err()
        );
        assert!(Config::parse("[alarm]\nsmtp_tls = \"ssl\"").is_err());
        assert!(Config::parse("[alarm]\noccupancy_clear_minutes = 0").is_err());
    }

    #[test]
    fn files_are_read() {
        let dir = std::env::temp_dir().join(format!("entrylens-config-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let file = |name: &str, text: &str| {
            let path = dir.join(name);
            std::fs::write(&path, text).unwrap();
            path.to_str().unwrap().to_owned()
        };
        let good = file("good.toml", "title = \"Nasi Nemci\"");
        let bad = file("bad.toml", "titel = 1");
        let missing = dir.join("missing.toml").to_str().unwrap().to_owned();

        assert_eq!(Config::read(&good, true).unwrap().title, "Nasi Nemci");
        // A missing default file means the defaults; a missing named file is an error.
        assert_eq!(Config::read(&missing, false).unwrap().title, "Entrylens");
        assert!(
            Config::read(&missing, true)
                .unwrap_err()
                .starts_with("cannot read")
        );
        // Errors name the file.
        assert!(Config::read(&bad, true).unwrap_err().starts_with(&bad));
        std::fs::remove_dir_all(&dir).unwrap();
    }

    #[test]
    fn unknown_keys_are_rejected() {
        assert!(Config::parse("lisen = \"127.0.0.1:9000\"").is_err());
    }
}
