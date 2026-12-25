// SPDX-License-Identifier: MPL-2.0

use std::io::IsTerminal;
use std::net::SocketAddr;
use std::path::PathBuf;
use std::process::ExitCode;

use entrylens::auth::{self, Role};
use entrylens::config::{self, Config};
use entrylens::events::Events;
use entrylens::sensors;
use tokio::net::TcpListener;
use tracing_subscriber::EnvFilter;

const USAGE: &str = "\
Entrylens application server: rooms, doorways and passages counted by Entrylens sensors, with a
web interface showing the occupancy of the rooms.

Usage: entrylens [OPTIONS]
       entrylens user add <NAME> [--admin]   Add a user (a viewer unless --admin)
       entrylens user passwd <NAME>          Set a user's password, ending their sessions
       entrylens user remove <NAME>          Remove a user, ending their sessions
       entrylens user list                   List the users and their roles

The user commands ask for the password on the terminal. Run them as the user that owns the
database, e.g. sudo -u entrylens entrylens user add admin --admin

Options:
  -h, --help     Print this help and exit
  -V, --version  Print the version and exit

Configuration: a TOML file, {config} by default, with the optional keys
listen, database and title, and the [monitoring], [chirpstack], [http] and [alarm] sections.

Environment:
  ENTRYLENS_CONFIG     Path of the configuration file
  ENTRYLENS_DOWNLOADS  Folder with the released firmware (default /usr/share/entrylens)
  RUST_LOG             Log level, e.g. debug (default info)
  TZ                   Time zone of the local days (default: the system's)
";

#[tokio::main]
async fn main() -> ExitCode {
    // No options other than help, version and the user commands: everything else is in the
    // configuration file.
    let arguments: Vec<String> = std::env::args().skip(1).collect();
    if arguments.first().is_some_and(|a| a == "user") {
        return match user_command(&arguments[1..]).await {
            Ok(()) => ExitCode::SUCCESS,
            Err(e) => {
                eprintln!("entrylens: {e}");
                ExitCode::FAILURE
            }
        };
    }
    if let Some(argument) = arguments.first() {
        return match argument.as_str() {
            "-h" | "--help" => {
                print!("{}", USAGE.replace("{config}", config::DEFAULT_PATH));
                ExitCode::SUCCESS
            }
            "-V" | "--version" => {
                println!("entrylens {}", env!("CARGO_PKG_VERSION"));
                ExitCode::SUCCESS
            }
            _ => {
                eprintln!("entrylens: unknown argument '{argument}'; see 'entrylens --help'");
                ExitCode::from(2)
            }
        };
    }
    let filter = EnvFilter::try_from_default_env().unwrap_or_else(|_| "info".into());
    // At the debug level, lettre would log the password of the mail server.
    let filter = filter.add_directive("lettre=info".parse().expect("a valid directive"));
    tracing_subscriber::fmt()
        .with_env_filter(filter)
        // Colours only on a terminal: not into journald, where fail2ban reads the lines.
        .with_ansi(std::io::stdout().is_terminal())
        .init();
    match run().await {
        Ok(()) => ExitCode::SUCCESS,
        Err(e) => {
            tracing::error!("{e}");
            ExitCode::FAILURE
        }
    }
}

async fn run() -> Result<(), String> {
    let mut config = Config::load()?;
    let downloads = std::env::var_os("ENTRYLENS_DOWNLOADS")
        .map_or_else(|| sensors::DEFAULT_DOWNLOADS.into(), PathBuf::from);
    config.monitoring.firmware = match sensors::released_firmware(&downloads) {
        Ok(version) => {
            tracing::info!("released firmware: {version}");
            Some(version)
        }
        Err(e) => {
            tracing::warn!("{e}: sensors with outdated firmware are not highlighted");
            None
        }
    };
    let database = config.database.display();
    let pool = entrylens::db::connect(&config.database)
        .await
        .map_err(|e| format!("cannot open database {database}: {e}"))?;
    let listener = TcpListener::bind(config.listen)
        .await
        .map_err(|e| format!("cannot listen on {}: {e}", config.listen))?;
    tracing::info!("listening on {}, database {database}", config.listen);
    let mailer = entrylens::alarms::Smtp::new(&config.alarm)?;
    if mailer.is_none() {
        tracing::warn!("no [alarm] recipients set: the alarms send no e-mails");
    }
    if config.chirpstack.token.is_none() {
        tracing::warn!("no [chirpstack] token set: the sensor reports are refused");
    }
    if !config.http.secure_cookies {
        tracing::warn!("[http] secure_cookies is off: use it only without HTTPS, in development");
    }
    // The development users must not get onto a public server.
    let weak = auth::users_with_name_as_password(&pool)
        .await
        .map_err(|e| format!("cannot read the users: {e}"))?;
    if !weak.is_empty() {
        let names = weak.join(", ");
        if config.http.secure_cookies {
            return Err(format!(
                "users with their name as password ({names}): set other passwords with \
                 'entrylens user passwd <name>', or remove them"
            ));
        }
        tracing::warn!("users with their name as password, only for development: {names}");
    }
    if auth::list_users(&pool).await.is_ok_and(|u| u.is_empty()) {
        tracing::warn!("no users: add one with 'entrylens user add <name> --admin'");
    }
    let state = entrylens::AppState {
        pool: pool.clone(),
        monitoring: config.monitoring.clone(),
        chirpstack: config.chirpstack.clone(),
        events: Events::default(),
        http: config.http.clone(),
        throttle: Default::default(),
    };
    let events = state.events.clone();
    let checker = entrylens::alarms::Checker {
        pool: pool.clone(),
        limits: config.monitoring.clone(),
        alarm: config.alarm.clone(),
        title: config.title.clone(),
    };
    let alarms = tokio::spawn(entrylens::alarms::run(checker, mailer, events.clone()));
    // With each connection's address, for the client's address (see `auth::ClientIp`).
    let app =
        entrylens::app(state, &config.title).into_make_service_with_connect_info::<SocketAddr>();
    axum::serve(listener, app)
        .with_graceful_shutdown(async move {
            shutdown().await;
            // The pages' event streams never end by themselves.
            events.stop();
        })
        .await
        .map_err(|e| e.to_string())?;
    // It ends with the event streams; an e-mail being sent finishes first.
    let _ = alarms.await;
    pool.close().await;
    tracing::info!("stopped");
    Ok(())
}

/// Completes on SIGTERM (systemd stop) or Ctrl+C; in-flight requests are then finished.
async fn shutdown() {
    let terminate = async {
        match tokio::signal::unix::signal(tokio::signal::unix::SignalKind::terminate()) {
            Ok(mut signal) => {
                signal.recv().await;
            }
            Err(_) => std::future::pending().await,
        }
    };
    tokio::select! {
        _ = tokio::signal::ctrl_c() => {}
        _ = terminate => {}
    }
}

/// `entrylens user ...`: manages the users in the configured database.
async fn user_command(arguments: &[String]) -> Result<(), String> {
    let usage = "usage: entrylens user add <name> [--admin] | passwd <name> | remove <name> | list";
    let arguments: Vec<&str> = arguments.iter().map(String::as_str).collect();
    let config = Config::load()?;
    let open = || async {
        entrylens::db::connect(&config.database)
            .await
            .map_err(|e| format!("cannot open database {}: {e}", config.database.display()))
    };
    match arguments.as_slice() {
        ["add", name, role @ ..] if role.is_empty() || role == ["--admin"] => {
            let role = if role.is_empty() {
                Role::Viewer
            } else {
                Role::Admin
            };
            let name = auth::valid_name(name)?;
            let password = new_password()?;
            auth::add_user(&open().await?, name, &password, role).await?;
            println!("added {role} {name}");
        }
        ["passwd", name] => {
            let password = new_password()?;
            auth::set_password(&open().await?, name, &password).await?;
            println!("password of {} set, their sessions ended", name.trim());
        }
        ["remove", name] => {
            auth::remove_user(&open().await?, name).await?;
            println!("removed {}", name.trim());
        }
        ["list"] => {
            for (name, role) in auth::list_users(&open().await?)
                .await
                .map_err(|e| e.to_string())?
            {
                println!("{name}\t{role}");
            }
        }
        _ => return Err(usage.to_owned()),
    }
    Ok(())
}

/// A new password, typed twice on the terminal without echo.
fn new_password() -> Result<String, String> {
    let read = |prompt| {
        rpassword::prompt_password(prompt).map_err(|e| format!("cannot read the password: {e}"))
    };
    let password = read("Password: ")?;
    auth::valid_password(&password)?;
    if read("Again: ")? != password {
        return Err("the passwords differ".to_owned());
    }
    Ok(password)
}
