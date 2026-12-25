# Entrylens Android app

The phone app for installing and maintaining the sensors over NFC (top-level `README.md`),
described in [DESIGN.md](DESIGN.md).

A standard Android Studio project: Kotlin, Jetpack Compose with Material 3, Gradle with the
Kotlin DSL and the version catalog `gradle/libs.versions.toml`. Minimum Android 8.0 (API 26).

## Build

Install [Android Studio](https://developer.android.com/studio), for example
`sudo snap install android-studio --classic`. Its setup wizard installs the Android SDK; then
open the `android` folder.

On the command line, use the JDK bundled with Android Studio, version 25 as the Gradle daemon
asks for in `gradle/gradle-daemon-jvm.properties`. For the snap:

    export JAVA_HOME=/snap/android-studio/current/jbr
    make debug                 # app/build/outputs/apk/debug/app-debug.apk
    make test                  # unit tests
    ./gradlew installDebug     # to the phone connected by adb

`net/ServerIntegrationTest` also runs the API client against a development server with the
development users (`../server/backend/dev-users.sql`), when `ENTRYLENS_TEST_SERVER` names it, e.g.
`ENTRYLENS_TEST_SERVER=http://127.0.0.1:8080 ./gradlew testDebugUnitTest`; it creates two rooms
and a doorway.

## Trying it with the development server

Start the server on this machine as its README describes (`make dev` in `../server`). The app learns
its server from the QR code of the web interface's "Android app" page, which holds the address the
page is open at, so open the page at an address that the phone reaches too, either

- over the LAN: `http://<the computer's LAN address>:8080`; under WSL, with the Windows port
  forwarding in the server README; or
- over USB: `http://localhost:8080`, after `adb reverse tcp:8080 tcp:8080`.

Only debug builds accept a plain HTTP address.

The server offers the releases in `../deploy/releases/` for download. To try an update there:

- **Firmware**: publish a test release in `../firmware/`, signed with the key that the sensor's
  bootloader and firmware were built with, so the development key for a development sensor
  (firmware README "Releasing"):

      make publish TEST=1 KEY=~/.config/entrylens/dev-signing.pem PUBLIC=dev.pub

- **App**: raise `versionName` in `app/build.gradle.kts` and run `make publish TEST=1` here, on the
  same computer, so with the same debug key.

## Releasing

`make publish` builds and signs the app, and puts it into `../deploy/releases/app/`, with its
`index.json` and the link `entrylens.apk`, which the web interface offers for download. The server's
package takes it from there ([deploy README](../deploy/README.md#release-process)).

Once, make the release key. Keep the file and its password safe and backed up: without them, no
phone accepts another update.

```sh
/snap/android-studio/current/jbr/bin/keytool -genkeypair -alias entrylens -keyalg RSA \
    -keysize 4096 -validity 10000 -keystore ~/.config/entrylens/app-signing.p12
```

For each release:

1. Raise `versionName` in `app/build.gradle.kts` and commit it.
2. Run `make publish`, which asks for the password of the key. It refuses uncommitted changes, a
   version that is not higher than the published one, and another key than that of the previous
   release. For the first release, delete `../deploy/releases/app/` before, as it holds a test
   release with another key.

`make publish TEST=1` publishes a debug build, signed with this computer's debug key, for tests
only. It also accepts uncommitted changes and the same version again; the app offers only a higher
version as an update.

## Source layout

- `MainActivity.kt`: the start; shows the screen that the state asks for. `ui/`: the screens.
- `AppViewModel.kt`: login, the tap, the doorway assignment and the downloads; `UiState.kt`: what
  the screens show; `SessionStore.kt`: the paired server and the login.
- `update/`: the update protocol on one connection (`Upload.kt`), the upload over several of them
  (`Uploader.kt`), the release index and downloads (`Releases.kt`), and the app's own update
  (`AppUpdater.kt`, `AppRelease.kt`, `AppInstaller.kt`).
- `net/`: HTTP, the server's API and the QR code's contents (`LoginCode`).
- `nfc/`: Android's reader mode (`TagReader`), a connection to a tag (`NearTag`), the ST25DV
  commands (`St25dv`), the link that rides out the NFC connection's gaps (`TagLink`), and the tag's
  contents (`SensorTag`).
- `res/values/strings.xml`: every text the user sees. Code without access to the resources names a
  text by a `UiText`, which the screens resolve.
