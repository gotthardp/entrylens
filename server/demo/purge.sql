-- SPDX-License-Identifier: MPL-2.0
--
-- Deletes all passages (the demo data) and the occupancy and daily values computed from them,
-- the sensors' reported status and sessions, and the alarms, e.g. before going live or before
-- re-running passages.sql.
-- Rooms and doorways are kept.
--
--   sqlite3 entrylens.db < purge.sql

BEGIN;
DELETE FROM daily;
DELETE FROM occupancy;
DELETE FROM passages;
UPDATE doorways SET fault = 0, view_code = 0, voltage_mv = NULL, last_report = NULL, dev_addr = NULL,
    f_cnt = NULL, inbound_total = NULL, outbound_total = NULL, firmware = NULL;
UPDATE alarms SET raised = NULL, clear_since = NULL, subject = NULL, body = NULL;
COMMIT;
