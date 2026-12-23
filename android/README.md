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
    ./gradlew assembleDebug    # app/build/outputs/apk/debug/app-debug.apk
    ./gradlew installDebug     # to the phone connected by adb
    ./gradlew test             # unit tests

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

It serves the downloads from `~/entrylens-release`: release a development build into its `firmware/`
with `fw_image.py release ... --development` (firmware README "Releasing").

To try the app's own update, build an APK with a later `versionName` (`app/build.gradle.kts`) on the
same computer, so with the same debug key, and put it into the folder as `app/entrylens-0.2.0.apk`
with its `app/index.json` (DESIGN.md Section 2). The web interface's download link needs a copy
named `app/entrylens.apk`.

The firmware release must be signed with the key the sensor's bootloader and firmware were built
with: the development key for a development sensor.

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
