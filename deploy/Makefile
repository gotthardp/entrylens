# SPDX-License-Identifier: MPL-2.0
#
# Builds the .deb package with the server, the Android app and the firmware; see README.md. Run
# `make help` for the targets.

# Folder with the releases of the Android app and the firmware, in app/ and firmware/. They are only
# copied from there, not built.
RELEASES ?= $(CURDIR)/releases
# TEST=1 makes a package for tests only: it allows test releases of the app and the firmware, and
# uncommitted changes. Its version is lower than the release's, which thus replaces it.
TEST ?=

# The packages, and the staging folder: the package's files, laid out as on the server.
BUILD := $(CURDIR)/build
STAGE := $(BUILD)/stage
VERSION := $(shell sed -n 's/^version = "\(.*\)"$$/\1/p' ../server/backend/Cargo.toml | head -n 1)
ifneq ($(TEST),)
VERSION := $(VERSION)~test$(shell date -u +%Y%m%d%H%M)
endif

.PHONY: help deb committed install clean

## help: Show the targets
help:
	@sed -n 's/^## /  /p' $(MAKEFILE_LIST)

## deb: Build the .deb package into build/ (TEST=1: for tests only)
# The server comes last, as it takes longest: a missing release is found before.
deb: committed
	rm -rf $(STAGE)
	$(MAKE) -C ../firmware install DESTDIR=$(STAGE) RELEASES=$(abspath $(RELEASES)) TEST=$(TEST)
	$(MAKE) -C ../android install DESTDIR=$(STAGE) RELEASES=$(abspath $(RELEASES)) TEST=$(TEST)
	$(MAKE) install DESTDIR=$(STAGE)
	$(MAKE) -C ../server install DESTDIR=$(STAGE)
	./build-deb.sh $(STAGE) "$(VERSION)" $(BUILD)

# The documentation is not in the package.
committed:
	@[ -n "$(TEST)" ] || { changes=$$(git status --porcelain -- . ../server ../LICENSE ':!*.md') && \
	    [ -z "$$changes" ]; } || \
	    { echo "uncommitted changes in deploy/ or server/: commit them, or use TEST=1" >&2; exit 1; }

## install: Copy the service, its settings and the fail2ban files into DESTDIR, for the package
install:
	install -D -m 644 entrylens.service $(DESTDIR)/usr/lib/systemd/system/entrylens.service
	install -D -m 644 sysusers.conf $(DESTDIR)/usr/lib/sysusers.d/entrylens.conf
	install -D -m 640 entrylens.toml $(DESTDIR)/etc/entrylens.toml
	install -D -m 644 fail2ban/filter.conf $(DESTDIR)/etc/fail2ban/filter.d/entrylens.conf
	install -D -m 644 fail2ban/jail.conf $(DESTDIR)/etc/fail2ban/jail.d/entrylens.conf
	install -D -m 644 ../LICENSE $(DESTDIR)/usr/share/doc/entrylens/copyright

## clean: Remove the packages and the staging folder; keeps the releases
clean:
	rm -rf $(BUILD)
