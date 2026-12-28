# CLAUDE.md

Guidance for working on the Entrylens application server. [DESIGN.md](DESIGN.md) describes the
system (what it does, and its architecture); [README.md](README.md) covers configuration and
development, [user-guide.md](../docs/user-guide.md) running the server; the details are in the code.


## Layout

- `backend/` - Rust server: `src/`, `migrations/`, `tests/`; `openapi.json` is generated and
  committed, `dev.toml` is the development configuration.
- `frontend/` - React app: one file per page in `src/pages/`, their parts in `src/components/`.
  Every server call goes through the hooks in `src/api/queries.ts`, which own the query keys;
  `src/api/live.ts` follows the server's event stream. `src/site.ts` reads the site's name and
  version that the server fills into `index.html`.
- `demo/` - SQL scripts with the demo data.
- `../deploy/` - the `.deb` package (`make deb` there), which also contains the Android app and the
  firmware.


## Commands

Run from `server/`; the [README](README.md#development) and `make help` list the targets.

- Before finishing a change, run `make lint` and `make test`; after an API change, `make api` (a
  test fails if `openapi.json` is out of date).
- One backend test: `cd backend && cargo test --test calculations <name>`.
- The user often has `make dev` running; do not stop it, but say when the backend must be
  restarted (backend code or a new migration). `make demo` needs it stopped.


## Conventions

- Keep the server simple: add only what the current work needs.
- Terms: a sensor reports a **fault** (a fault code, 0 = none), never an "error"; a **failed**
  sensor reports a fault or no report within `no_report_hours` (also none, without a sensor); a room
  is **crowded** when its current occupancy exceeds its threshold; the pages are **Monitoring**
  (`/`) and **Configuration** (`/admin`); a doorway without an outside room leads to the **outside
  corridor**; a user is a **viewer** (Monitoring only) or an **administrator** (everything).
- Every source file and script starts with an `SPDX-License-Identifier: MPL-2.0` comment (after
  a shebang). Exempt are settings and package metadata files, which allow no comments or declare
  the licence themselves, and the migrations, whose every byte sqlx checksums.
- Released migrations are never changed (sqlx checksums them, and installed databases have applied
  them); add a new numbered migration. Until the first release, change `0001_initial.sql` instead;
  development databases are then recreated with `make demo`.
- Times are Unix seconds; local days are computed in SQL. Results depend on the time zone, so the
  tests run in `Europe/Prague` (`backend/.cargo/config.toml`, `frontend/package.json`).
- Frontend: colours from the Ant Design theme tokens; red (`colorError`) marks faults and warnings
  only, so the chart palette has no red. Match the existing code's style and comment density.
- The demo data shows every feature of the web interface, including both warnings and every
  highlighted sensor status; update `demo/layout.sql` (rooms and doorways) or `demo/passages.sql`
  (passages and the sensors' reports) when a feature needs it.
- Docs: Markdown wrapped at 100 characters (tables excepted). `DESIGN.md` records only what the
  code does not show; its Monitoring and Configuration sections are informal, for users, without
  IDs; its Architecture is terse lists, tables and SQL. Code details belong in code comments.


## Testing

- Backend: the calculations against hand-written passages, `occupancy` and `daily` rows; the
  sensor reports (`tests/reports.rs`) against the rows they should store and `demo/check.sql`;
  the API against an in-memory database, logged in as an administrator, and the access of every
  OpenAPI path by role; `make coverage` shows what is covered.
- Frontend: `tsc`, ESLint and Prettier; unit tests for the pure logic (`range.ts`, `sort.ts`,
  `text.ts`, `api/live.ts`); the pages are tested manually against the demo data.
