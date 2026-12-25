# SPDX-License-Identifier: MPL-2.0
#
# Builds the app, publishes its releases, and installs the current one into the server's package;
# see README.md. Run `make help` for the targets.

# Folder with the releases; the app's is in app/.
RELEASES ?= $(abspath ../deploy/releases)
# Keystore with the key that signs the release; apksigner asks for its password.
KEY ?= $(HOME)/.config/entrylens/app-signing.p12
# TEST=1 publishes the debug APK instead of the release, for tests only.
TEST ?=

# The JDK of Android Studio, and the newest build tools of its SDK.
export JAVA_HOME ?= /snap/android-studio/current/jbr
export PATH := $(JAVA_HOME)/bin:$(PATH)
ANDROID_HOME ?= $(HOME)/Android/Sdk
APKSIGNER := $(lastword $(sort $(wildcard $(ANDROID_HOME)/build-tools/*/apksigner)))

# One task at a time, so that the computer stays usable.
GRADLE := ./gradlew --no-daemon --max-workers=1
APK := app/build/outputs/apk

.PHONY: help release debug publish sdk committed install test clean

## help: Show the targets
help:
	@sed -n 's/^## /  /p' $(MAKEFILE_LIST)

## release: Build the release APK and sign it with KEY
release: sdk
	@[ -f "$(KEY)" ] || { echo "missing $(KEY): see README.md" >&2; exit 1; }
	$(GRADLE) assembleRelease
	$(APKSIGNER) sign --ks $(KEY) --out $(APK)/release/app-release.apk \
	    $(APK)/release/app-release-unsigned.apk

## debug: Build the debug APK, signed with this computer's debug key
# Unlike the release, it also connects over plain HTTP, for the development server.
debug:
	$(GRADLE) assembleDebug

## publish: Build the release APK and put it into RELEASES (TEST=1: the debug APK, for tests only)
publish: sdk $(if $(TEST),debug,committed release)
	python3 tools/app_release.py publish \
	    $(APK)/$(if $(TEST),debug/app-debug.apk,release/app-release.apk) $(RELEASES)/app \
	    --apksigner $(APKSIGNER) $(if $(TEST),--test)

# Checked before the build, although only the signing needs it.
sdk:
	@[ -x "$(APKSIGNER)" ] || \
	    { echo "missing the build tools of the Android SDK in $(ANDROID_HOME)" >&2; exit 1; }

# The documentation is not in the app.
committed:
	@changes=$$(git status --porcelain -- . ':!*.md') && [ -z "$$changes" ] || \
	    { echo "uncommitted changes in android/: commit them, or use TEST=1" >&2; exit 1; }

## install: Check the release in RELEASES and copy it into DESTDIR, for the package (../deploy)
install:
	python3 tools/app_release.py install $(RELEASES)/app $(DESTDIR)/usr/share/entrylens/app \
	    $(if $(TEST),--test)

## test: Run the unit tests
test:
	$(GRADLE) test

## clean: Remove the build output; keeps the releases
clean:
	rm -rf build app/build
