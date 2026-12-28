# Entrylens deployment

This folder builds the `.deb` package that installs Entrylens on a server. The whole installation at
a museum, with the server, the gateway and the sensors, is described step by step in
[installation.md](../docs/installation.md).


## Build machine

Build on Ubuntu 26.04, as the Rust and Node.js of Debian 13 are too old, and on the CPU architecture
of the server the package is for. The package needs these tools; those for the firmware and the app
are in their READMEs:

```sh
sudo apt install build-essential git python3 rustc cargo nodejs npm
```


## Release process

The package contains the server, the Android app and the firmware, so one installation updates all
three, in versions tested together.

First, the firmware and the app are published, each only when it changed. They are signed, so this
is done once per version, and the results are kept in `releases/`. For the firmware, it includes the
delta update from the previous release:

```
firmware/  -- make publish --> releases/firmware/
android/   -- make publish --> releases/app/
```

Then `make deb` builds the package. It copies the published firmware and app, builds the server, and
runs all of this:

```
releases/firmware/  -- make install --+
releases/app/       -- make install --+
server/             -- make install --+--> build/stage/ -- build-deb.sh --> build/entrylens_*.deb
deploy/             -- make install --+
```

| Folder in `deploy/` | Contents                                        | Kept                       |
|---------------------|-------------------------------------------------|----------------------------|
| `releases/`         | the current release of the firmware and the app | until the next release     |
| `build/`            | the finished packages                           | until `make clean`         |
| `build/stage/`      | the package's files, laid out as on the server  | until the next `make deb`  |

git ignores these folders. `releases/` cannot be built again, so back it up. The server has a copy
in `/usr/share/entrylens/`, but without the firmware's `.bin` file, which is only for production.
Every command that uses `releases/` takes another folder with `RELEASES=<folder>`.

### 1. Firmware, if it changed

In `../firmware/`; the details are in its [README](../firmware/README.md#releasing):

1. Raise the version in `VERSION` and commit it.
2. Copy the previous release from the server into `releases/firmware/`, as the delta update is made
   from it.
3. Run `make publish`. It builds and signs the firmware, calculates the delta update, and replaces
   the previous release in `releases/firmware/`.
4. Test the update on a bench sensor. `make dev` in `../server/` serves `releases/` to the phone.

### 2. App, if it changed

In `../android/`; the details are in its [README](../android/README.md#releasing):

1. Raise `versionName` in `app/build.gradle.kts` and commit it.
2. Run `make publish`. It builds and signs the app, and replaces the previous release in
   `releases/app/`.

### 3. Server version, always

The package has the server's version, so raise it also when only the app or the firmware is new:

1. Raise the `version` in `../server/backend/Cargo.toml`.
2. Run `make api` in `../server/`, which updates the files that repeat the version.
3. Commit the changes.

### 4. Package

Run `make deb` in this folder. It empties `build/stage/`, and has each component put its files there
with `make install`:

| Component   | What `make install` does                                        | Installed into                   |
|-------------|-----------------------------------------------------------------|----------------------------------|
| `firmware/` | checks and copies `releases/firmware/`, without the `.bin` file | `/usr/share/entrylens/firmware/` |
| `android/`  | checks and copies `releases/app/`                               | `/usr/share/entrylens/app/`      |
| `deploy/`   | copies the service, its settings and the fail2ban files         | `/usr/lib/`, `/etc/`             |
| `server/`   | builds the program if a source changed (`make release`), and copies it | `/usr/bin/`               |

Then `build-deb.sh` adds the package's description and scripts from `debian/`, and packs everything
into `build/entrylens_<version>_<arch>.deb`.

`make deb` stops if:

- `server/` or `deploy/` has uncommitted changes, other than in the documentation;
- a release is missing, or does not match its `index.json`;
- the firmware's version is not a release, or the app is not signed with a release key.

### 5. Installation

1. Check that the package installs on Debian:
   `dpkg-deb -f build/entrylens_<version>_<arch>.deb Depends` must ask for a `libc6` no newer than
   Debian's, 2.41 in Debian 13.
2. [Install it](../docs/installation.md#entrylens); on a server that already runs Entrylens, this is
   also the upgrade. The phones then get the new app and firmware from the server.


## Test package

`make deb TEST=1` makes a package for tests only: it also accepts test releases of the firmware and
the app, and uncommitted changes. Its version, e.g. `0.1.0~test202612251430`, is lower than the
release's, which thus replaces it.
