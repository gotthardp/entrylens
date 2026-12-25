# SPDX-License-Identifier: MPL-2.0
#
# The server: its backend with the frontend built in. See README.md, and run `make help` for the
# targets. The backend and the frontend have Makefiles of their own, for work on only one of them;
# a target of the same name does the same there.

# Backend configuration used by `make dev` and `make run`, relative to backend/.
CONFIG ?= dev.toml

# Folder with the releases of the Android app and the firmware, in app/ and firmware/. `make dev`
# serves them for download, and the backend compares the sensors' firmware with the released one.
RELEASES ?= $(abspath ../deploy/releases)

.PHONY: help release debug install dev caddy run demo test coverage lint format api clean

## help: Show the targets
help:
	@sed -n 's/^## /  /p' $(MAKEFILE_LIST)

## release: Build the release binary, with the frontend in it
release:
	$(MAKE) -C frontend build
	$(MAKE) -C backend release

## debug: Build the frontend and the debug binary, without starting it (see dev, run)
debug:
	$(MAKE) -C frontend build
	$(MAKE) -C backend debug

## install: Copy the release binary into DESTDIR, for the package (../deploy)
install: release
	install -D -m 755 backend/target/release/entrylens $(DESTDIR)/usr/bin/entrylens

## dev: Run the debug build behind Caddy, as in operation, and the frontend development server
# The backend and the proxy run in the background; Ctrl+C stops all three, and so does the
# frontend development server exiting by itself. The backend logs every request, and the raw
# ChirpStack events, as with `make run`; RUST_LOG=info is quieter.
dev: export RUST_LOG ?= entrylens=debug,tower_http=debug
dev: caddy debug
	cd backend && ENTRYLENS_CONFIG=$(CONFIG) ENTRYLENS_DOWNLOADS=$(abspath $(RELEASES)) \
	    cargo run -q & backend=$$!; \
	RELEASES=$(abspath $(RELEASES)) caddy run --config dev.Caddyfile --adapter caddyfile & proxy=$$!; \
	trap 'kill $$backend $$proxy 2>/dev/null' EXIT; \
	$(MAKE) -C frontend dev

# Checked before the build.
caddy:
	@command -v caddy >/dev/null || { echo "Caddy is missing: sudo apt install caddy" >&2; exit 1; }

## run: Run only the debug build, without Caddy (CONFIG, default dev.toml)
run:
	$(MAKE) -C frontend build
	$(MAKE) -C backend run CONFIG=$(CONFIG) RELEASES=$(abspath $(RELEASES))

## demo: Create the database backend/entrylens.db anew with demo data; stop the server first
demo:
	$(MAKE) -C backend demo RELEASES=$(abspath $(RELEASES))

## test: Run the tests of the frontend and the backend
test:
	$(MAKE) -C frontend test
	$(MAKE) -C frontend build
	$(MAKE) -C backend test

## coverage: Measure the backend's test coverage (needs the llvm package of rustc's version)
coverage:
	$(MAKE) -C frontend build
	$(MAKE) -C backend coverage

## lint: Run all checks: rustfmt, clippy, tsc, ESLint, Prettier
lint:
	$(MAKE) -C backend lint
	$(MAKE) -C frontend lint

## format: Reformat the backend and the frontend
format:
	$(MAKE) -C backend format
	$(MAKE) -C frontend format

## api: Regenerate openapi.json and the frontend's types, after a change of the API or the version
api:
	$(MAKE) -C backend api
	$(MAKE) -C frontend api

## clean: Remove the build output; keeps the databases and the frontend's dependencies
clean:
	$(MAKE) -C backend clean
	$(MAKE) -C frontend clean
