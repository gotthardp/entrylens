# SPDX-License-Identifier: MPL-2.0
"""Host tests for setup_board.py. Run from the firmware folder:
python3 -m unittest discover -s Tests/host -p "test_*.py"
"""

import csv
import io
import os
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "tools"))
import setup_board  # noqa: E402


def checked(text):
    """A line as the setup firmware logs DEVEUI and KEY: text, " C", CRC-16/MODBUS."""
    return f"{text} C{setup_board.crc16_modbus(text.encode()):04X}"


# A passing run as the setup firmware logs it; the key is made up
PASS_LOG = """\
SETUP appsetup-1 UID64 0080E115070443F5 TARGET 100
STEP 1 PASS DEV 0x497 REV 0x1003 OPTR 0x3FFFF0AA [0 ms]
STEP 2 PASS ID 85 60 13 [131 ms]
STEP 3 PASS found 2D 53 57 [12 ms]
STEP 4 PASS IC_REF 0x50 [0 ms]
STEP 5 PASS +5V 4944 mV VDDA 3315 mV [1 ms]
STEP 6 PASS image VL53L8CX_2.0.0 kept, config kept [589 ms]
STEP 7 PASS config kept, record kept LW:D0:0000000000000000:AC1F09FFFE123456:FFFF0001:CD46B [3 ms]
STEP 8 PASS found 29 2D 53 57 [12 ms]
STEP 9 PASS valid 64 median 92 mm target 100 mm [2453 ms]
""".splitlines() + [checked("DEVEUI AC1F09FFFE123456 RAK"),
                    checked("KEY 00112233445566778899AABBCCDDEEFF"), "RESULT PASS"]

FAIL_LOG = [l for l in PASS_LOG if not l.startswith(("STEP 8", "STEP 9", "RESULT"))] + [
    "STEP 8 FAIL found 2D 53 57 [12 ms]", "STEP 9 SKIP", "RESULT FAIL 8"]

WATCHDOG_LOG = ["SETUP appsetup-1 UID64 0080E115070443F5 TARGET 100", "RESULT FAIL watchdog"]


def replace(lines, start, new):
    """lines with the line that starts with start replaced by new."""
    return [new if l.startswith(start) else l for l in lines]


class TestTr005(unittest.TestCase):
    def test_spec_example(self):
        body = "LW:D0:1122334455667788:AABBCCDDEEFF0011:AABB1122:OAABBCCDDEEFF:SYYWWNNNNNN:PFOOBAR"
        self.assertEqual(setup_board.crc16_modbus(body.encode()), 0xAF2C)

    def test_board_string(self):
        eui, error = setup_board.check_tr005(
            "LW:D0:0000000000000000:AC1F09FFFE123456:FFFF0001:CD46B")
        self.assertEqual((eui, error), ("AC1F09FFFE123456", None))

    def test_bad_checksum(self):
        _, error = setup_board.check_tr005(
            "LW:D0:0000000000000000:AC1F09FFFE123456:FFFF0001:CD46A")
        self.assertEqual(error, "TR005 checksum mismatch")


class TestCheckLine(unittest.TestCase):
    def test_good(self):
        self.assertEqual(setup_board.check_line(checked("KEY 00FF")), "KEY 00FF")

    def test_corrupted_or_missing(self):
        line = checked("KEY 00112233445566778899AABBCCDDEEFF")
        self.assertIsNone(setup_board.check_line(line.replace("KEY 0011", "KEY 0013")))
        self.assertIsNone(setup_board.check_line("KEY 00112233445566778899AABBCCDDEEFF"))


class TestParseRun(unittest.TestCase):
    def test_pass(self):
        run = setup_board.parse_run(PASS_LOG)
        self.assertEqual(run["errors"], [])
        self.assertEqual(run["result"], "PASS")
        self.assertEqual((run["version"], run["target_mm"], run["test"]), ("appsetup-1", 100, None))
        self.assertEqual((run["dev_eui"], run["source"]), ("AC1F09FFFE123456", "RAK"))
        self.assertEqual(run["key"], "00112233445566778899AABBCCDDEEFF")
        self.assertEqual(run["steps"][9]["ms"], 2453)

    def test_fail_with_skips(self):
        run = setup_board.parse_run(FAIL_LOG)
        self.assertEqual(run["errors"], [])
        self.assertEqual((run["result"], run["failed"]), ("FAIL", [8]))

    def test_watchdog(self):
        run = setup_board.parse_run(WATCHDOG_LOG)
        self.assertEqual(run["errors"], [])
        self.assertTrue(run["watchdog"])

    def test_last_run_is_used(self):
        lines = ["SETUP appsetup-1 UID64 0080E115070443F5 TARGET 100", "STEP 1 PASS"] + PASS_LOG
        self.assertEqual(setup_board.parse_run(setup_board.last_run(lines))["errors"], [])

    def test_garbled_capture_is_incomplete(self):
        lines = list(PASS_LOG)
        lines[7] = "STEP g kept, recF09FFFE1234CD46B"   # dropped characters, as seen on the bench
        self.assertNotEqual(setup_board.parse_run(lines)["errors"], [])

    def test_missing_result(self):
        self.assertNotEqual(setup_board.parse_run(PASS_LOG[:-1])["errors"], [])

    def test_malformed_setup_line(self):
        lines = replace(PASS_LOG, "SETUP", "SETUP appsetup-1 UID64 0080E1150704")
        self.assertIn("SETUP line malformed", setup_board.parse_run(lines)["errors"])

    def test_result_contradicts_steps(self):
        lines = PASS_LOG[:-1] + ["RESULT FAIL 5"]
        self.assertIn("RESULT does not match the step results",
                      setup_board.parse_run(lines)["errors"])

    def test_nfc_deveui_differs(self):
        lines = replace(PASS_LOG, "DEVEUI", checked("DEVEUI AC1F09FFFE123457 RAK"))
        self.assertIn("step 7: TR005 DevEUI differs from the DEVEUI line",
                      setup_board.parse_run(lines)["errors"])

    def test_key_missing(self):
        lines = [l for l in PASS_LOG if not l.startswith("KEY")]
        self.assertIn("KEY line missing, malformed or checksum wrong",
                      setup_board.parse_run(lines)["errors"])

    def test_key_corrupted(self):
        key_line = checked("KEY 00112233445566778899AABBCCDDEEFF")
        lines = replace(PASS_LOG, "KEY", key_line.replace("KEY 0011", "KEY 0013"))
        self.assertIn("KEY line missing, malformed or checksum wrong",
                      setup_board.parse_run(lines)["errors"])

    def test_board_id(self):
        self.assertEqual(setup_board.board_id(setup_board.parse_run(PASS_LOG)), "AC1F09FFFE123456")
        run = setup_board.parse_run(WATCHDOG_LOG)
        self.assertEqual(setup_board.board_id(run), "UID64_0080E115070443F5")


class TestBuildProblems(unittest.TestCase):
    def problems(self, setup_line):
        return setup_board.build_problems(setup_board.parse_run(replace(PASS_LOG, "SETUP",
                                                                        setup_line)))

    def test_production(self):
        self.assertEqual(self.problems("SETUP appsetup-1 UID64 0080E115070443F5 TARGET 100"), [])

    def test_development(self):
        self.assertEqual(len(self.problems(
            "SETUP 15ff1fb-dirty UID64 0080E115070443F5 TARGET 0 TEST inject=RAILS_OFF")), 3)


class TestCaptureRun(unittest.TestCase):
    def test_retry_after_garbled_capture(self):
        actions = []

        def fake_capture(port, action):
            actions.append(action)
            return PASS_LOG[:5] if len(actions) == 1 else PASS_LOG

        with mock.patch.object(setup_board, "capture", fake_capture), \
                redirect_stdout(io.StringIO()):
            captured, run = setup_board.capture_run("/dev/null", "fw.elf")
        self.assertEqual(run["errors"], [])
        self.assertIs(actions[1], setup_board.reset_board)
        # Both attempts are kept for the log
        self.assertEqual(captured[0], "# attempt 1 (flash)")
        self.assertIn("# attempt 2 (reset)", captured)
        self.assertEqual(len(captured), 2 + 5 + len(PASS_LOG))

    def test_gives_up(self):
        with mock.patch.object(setup_board, "capture", lambda port, action: []), \
                redirect_stdout(io.StringIO()):
            with self.assertRaises(setup_board.StationError):
                setup_board.capture_run("/dev/null", "fw.elf")


class TestStore(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.keys_path = os.path.join(self.tmp.name, "keys.csv")

    def test_log_and_key(self):
        run = setup_board.parse_run(PASS_LOG)
        log_path = setup_board.store(self.tmp.name, PASS_LOG, run)
        with open(log_path, encoding="ascii") as log:
            text = log.read()
        self.assertNotIn("KEY", text)
        self.assertIn("RESULT PASS", text)
        with open(self.keys_path, newline="", encoding="ascii") as keys:
            rows = list(csv.reader(keys))
        self.assertEqual(rows[0], setup_board.KEYS_HEADER)
        self.assertEqual(rows[1][:3], ["AC1F09FFFE123456", "00112233445566778899AABBCCDDEEFF",
                                       "RAK"])
        self.assertEqual(rows[1][-1], "PASS")
        self.assertEqual(os.stat(self.keys_path).st_mode & 0o777, 0o600)

    def test_keys_are_private_from_the_start(self):
        self.addCleanup(os.umask, os.umask(0))
        with mock.patch("os.chmod", side_effect=AssertionError("made private later")):
            setup_board.store(self.tmp.name, PASS_LOG, setup_board.parse_run(PASS_LOG))
        self.assertEqual(os.stat(self.keys_path).st_mode & 0o777, 0o600)

    def test_old_key_database_is_not_changed(self):
        with open(self.keys_path, "w", encoding="ascii") as keys:
            keys.write("dev_eui,app_key,dev_eui_source,uid64,time,testfw_version\n")
        with self.assertRaises(setup_board.StationError):
            setup_board.store(self.tmp.name, PASS_LOG, setup_board.parse_run(PASS_LOG))
        with open(self.keys_path, encoding="ascii") as keys:
            self.assertEqual(len(keys.readlines()), 1)


class TestRedact(unittest.TestCase):
    KEY = "00112233445566778899AABBCCDDEEFF"

    def test_complete_lines_are_unchanged(self):
        for line in PASS_LOG + FAIL_LOG + WATCHDOG_LOG + ["# attempt 1 (flash)"]:
            if not line.startswith("KEY "):
                self.assertEqual(setup_board.redact(line), line)

    def test_a_garbled_key_line_is_neither_shown_nor_stored(self):
        key_line = checked("KEY " + self.KEY)
        garbled = [key_line[n:] for n in range(1, 30)]
        garbled += ["DEVEUI AC1F09" + key_line[8:], "STEP 9 PASS valid" + key_line,
                    "STEP 9 PASS valid 6" + key_line[4:], "\ufffdEY " + self.KEY]
        for line in garbled:
            lines = PASS_LOG[:-2] + [line, "RESULT PASS"]
            with redirect_stdout(io.StringIO()) as shown, tempfile.TemporaryDirectory() as tmp:
                setup_board.show(line)
                run = setup_board.parse_run(lines)
                print(run["errors"])
                with open(setup_board.store(tmp, lines, run), encoding="ascii") as log:
                    text = log.read() + shown.getvalue()
            for part in ("8899", "AABB", "CCDDEEFF"):
                self.assertNotIn(part, text, line)


class TestMain(unittest.TestCase):
    def run_main(self, log=None, error=None, extra_args=()):
        """Runs main() with capture_run returning log or raising error; returns the exit code."""
        def fake_capture_run(port, elf):
            if error:
                raise error
            return log, setup_board.parse_run(log)

        with tempfile.TemporaryDirectory() as tmp, tempfile.NamedTemporaryFile() as elf, \
                mock.patch.object(setup_board, "capture_run", fake_capture_run), \
                redirect_stdout(io.StringIO()):
            return setup_board.main(["--elf", elf.name, "--data-dir", tmp, *extra_args])

    def test_pass(self):
        self.assertEqual(self.run_main(PASS_LOG), 0)

    def test_board_failed(self):
        self.assertEqual(self.run_main(FAIL_LOG), 1)

    def test_station_errors(self):
        self.assertEqual(self.run_main(error=setup_board.StationError("probe")), 2)
        self.assertEqual(self.run_main(error=PermissionError("data dir")), 2)
        self.assertEqual(self.run_main(error=KeyboardInterrupt()), 2)

    def test_development_build(self):
        log = replace(PASS_LOG, "SETUP", "SETUP 15ff1fb-dirty UID64 0080E115070443F5 TARGET 100")
        self.assertEqual(self.run_main(log), 2)
        self.assertEqual(self.run_main(log, extra_args=["--dev"]), 0)

    def test_missing_elf(self):
        with redirect_stdout(io.StringIO()):
            self.assertEqual(setup_board.main(["--elf", "/nonexistent.elf"]), 2)


if __name__ == "__main__":
    unittest.main()
