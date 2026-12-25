# SPDX-License-Identifier: MPL-2.0
#
# Commands for the frontend only; see ../README.md. Run `make help` for the targets, which install
# the dependencies by themselves.

.PHONY: help deps build dev test lint format api clean

## help: Show the targets
help:
	@sed -n 's/^## /  /p' $(MAKEFILE_LIST)

# Installed again only when package-lock.json changes. npm writes this file.
node_modules/.package-lock.json: package-lock.json
	npm ci

## deps: Install the dependencies, if they changed
deps: node_modules/.package-lock.json

# Rebuilt only when a source changes, as the backend embeds it and would be compiled again too. The
# folders are listed as well: their time changes when a file is added or deleted.
SOURCES := $(shell find src public) index.html package.json tsconfig.json vite.config.ts
dist/index.html: node_modules/.package-lock.json $(SOURCES)
	npm run build

## build: Build into dist/ (served by the backend), if a source changed
build: dist/index.html

## dev: Run the development server (reachable from the LAN)
dev: deps
	npm run dev

## test: Run the unit tests
test: deps
	npm test

## lint: Check types, ESLint and Prettier
lint: deps
	npm run lint

## format: Reformat with Prettier
format: deps
	npm run format

## api: Regenerate src/api/schema.d.ts from ../backend/openapi.json
api: deps
	npm run api

## clean: Remove the build output; keeps the dependencies
clean:
	rm -rf dist
