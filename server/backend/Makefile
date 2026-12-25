# SPDX-License-Identifier: MPL-2.0
#
# Commands for the backend only; see ../README.md. Run `make help` for the targets.
#
# The backend also serves the web pages, but this Makefile does not build them. To build or run the
# whole server, use the Makefile in ../.

# Configuration file used by `make run`.
CONFIG ?= dev.toml
# Database file created by `make demo`; the default is the one that dev.toml uses.
DATABASE ?= entrylens.db
# Folder with the releases; the firmware's is in firmware/. `make run` highlights the sensors with
# another firmware version; `make demo` gives this version to the demo sensors.
RELEASES ?= $(abspath ../../deploy/releases)

# Tools for `make coverage`. Their version must match rustc's LLVM (Ubuntu package llvm-<version>).
LLVM_VERSION = $(shell rustc -vV | sed -n 's/^LLVM version: \([0-9]*\).*/\1/p')
LLVM_PROFDATA ?= llvm-profdata-$(LLVM_VERSION)
LLVM_COV ?= llvm-cov-$(LLVM_VERSION)
# Everything that `make coverage` writes goes to target/coverage, also the temporary files, as /tmp
# may be too small.
COVERAGE := $(CURDIR)/target/coverage
COVERAGE_ENV := RUSTFLAGS="-C instrument-coverage" CARGO_TARGET_DIR=$(COVERAGE)/target \
	LLVM_PROFILE_FILE=$(COVERAGE)/profiles/%p-%m.profraw TMPDIR=$(COVERAGE)/tmp

# The folder must exist, even empty, when a debug build is compiled: otherwise that build does not
# find the web pages built later.
FRONTEND := ../frontend/dist

.PHONY: help release debug run demo test coverage lint format api clean

## help: Show the targets
help:
	@sed -n 's/^## /  /p' $(MAKEFILE_LIST)

## release: Build the release binary, for the package (needs the built frontend)
release:
	@[ -f $(FRONTEND)/index.html ] || \
	    { echo "the frontend is not built: run make release in ../" >&2; exit 1; }
	cargo build --release

$(FRONTEND):
	mkdir -p $@

## debug: Build the debug binary, without starting it (see run)
debug: | $(FRONTEND)
	cargo build

## run: Run the debug build with CONFIG (default dev.toml), logging at the debug level
run: | $(FRONTEND)
	ENTRYLENS_CONFIG=$(CONFIG) ENTRYLENS_DOWNLOADS=$(abspath $(RELEASES)) \
	    RUST_LOG=$${RUST_LOG:-entrylens=debug,tower_http=debug} cargo run

## demo: Create DATABASE (default entrylens.db) anew with demo data; stop the server first
# `user list` is run only to create the database: any command of the server creates a missing one,
# with its tables.
demo: | $(FRONTEND)
	rm -f $(DATABASE) $(DATABASE)-shm $(DATABASE)-wal
	mkdir -p target
	printf 'database = "%s"\n' "$(DATABASE)" > target/demo.toml
	ENTRYLENS_CONFIG=target/demo.toml cargo run -- user list
	sqlite3 $(DATABASE) < ../demo/layout.sql
	sqlite3 $(DATABASE) < ../demo/passages.sql
	[ ! -f $(RELEASES)/firmware/index.json ] || sqlite3 $(DATABASE) "UPDATE doorways \
	    SET firmware = json_extract(readfile('$(RELEASES)/firmware/index.json'), '$$.version') \
	    WHERE firmware = '1.0.0'"
	sqlite3 $(DATABASE) < ../demo/check.sql
	sqlite3 $(DATABASE) < dev-users.sql

## test: Run the tests
test: | $(FRONTEND)
	cargo test

## coverage: Measure the test coverage; details in target/coverage/html/index.html
coverage:
	rm -rf $(COVERAGE)/profiles
	mkdir -p $(COVERAGE)/tmp
	$(COVERAGE_ENV) cargo test --lib --tests
	$(LLVM_PROFDATA) merge -sparse $(COVERAGE)/profiles/*.profraw -o $(COVERAGE)/tests.profdata
	objects=$$($(COVERAGE_ENV) cargo test --lib --tests --no-run --message-format=json \
	        | grep -o '"executable":"[^"]*"' | cut -d'"' -f4 | sed 's/^/--object /'); \
	options="--instr-profile=$(COVERAGE)/tests.profdata --ignore-filename-regex=/.cargo/|/rustc[-/]|/tests/"; \
	$(LLVM_COV) report $$objects $$options && \
	$(LLVM_COV) show $$objects $$options --format=html --output-dir=$(COVERAGE)/html

## lint: Check formatting and run clippy
lint:
	cargo fmt --check
	cargo clippy --all-targets -- -D warnings

## format: Reformat with rustfmt
format:
	cargo fmt

## api: Regenerate openapi.json from the code
api: | $(FRONTEND)
	UPDATE_OPENAPI=1 cargo test --test api openapi

## clean: Remove the build output; keeps the databases
clean:
	cargo clean
