#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Entrylens board setup for the production station (DESIGN.md Section 2.4, steps 1 - 2).

One command per board, without operator input: flashes the setup firmware over SWD without a full
erase, shows and checks the UART log, stores the log under the board's DevEUI (or its UID64 if
step 6 failed) and moves the KEY line into the key database.

Steps 3 (option bytes, full erase, bootloader and operational firmware, read-out protection) and
4 (network server registration and join check) are not automated yet.

Usage: tools/setup_board.py [--port /dev/ttyACM0] [--elf build/Debug/appsetup.elf] [--dev]
Exit code: 0 pass, 1 board failed, 2 station error (including a refused development build).
"""

import argparse
import csv
import datetime
import functools
import os
import re
import subprocess
import sys
import time

FIRMWARE_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_ELF = os.path.join(FIRMWARE_DIR, "build", "Debug", "appsetup.elf")
DEFAULT_DATA_DIR = os.path.expanduser("~/entrylens-station")
DEFAULT_PORT = "/dev/ttyACM0"

OPENOCD = ["openocd", "-f", "interface/cmsis-dap.cfg", "-c", "transport select swd",
           "-f", "target/stm32wlx.cfg"]

STEP_COUNT = 9            # step 10 is the LED result
# The steps take at most 25.3 s; a hung step adds up to 32.8 s until the watchdog reset
RUN_TIMEOUT_S = 70
QUIET_AFTER_RESULT_S = 4  # the probe may reset the board again after flashing
CAPTURE_ATTEMPTS = 3

KEYS_HEADER = ["dev_eui", "app_key", "dev_eui_source", "uid64", "time", "appsetup_version",
               "result"]

SETUP_RE = re.compile(r"SETUP (\S+) UID64 ([0-9A-F]{16}) TARGET (\d+)(?: TEST (\S+))?")
DEVEUI_RE = re.compile(r"DEVEUI ([0-9A-F]{16}) (RAK|UID64)")
KEY_RE = re.compile(r"KEY ([0-9A-F]{32})")
# The other lines when complete: what is lost before the KEY line joins a step's to it, without the
# step's end
OTHER_LINE_RE = re.compile(r"STEP \d (PASS|FAIL) .*\[\d+ ms\]|STEP \d SKIP"
                           r"|RESULT (PASS|FAIL [\d,]+|FAIL watchdog)|# attempt \d+ \(\w+\)")
TR005_RE = re.compile(r"LW:D0:([0-9A-F]{16}):([0-9A-F]{16}):([0-9A-F]{8}):C([0-9A-F]{4})")


class StationError(Exception):
    """A problem of the station (probe, port, files), not of the board."""


# --- Log parsing --------------------------------------------------------------------------------

def crc16_modbus(data):
    """TR005 checksum, computed independently of the firmware."""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def check_tr005(text):
    """Returns (dev_eui, error) for a TR005 string; error is None if it is valid."""
    match = TR005_RE.search(text)
    if not match:
        return None, "no TR005 string"
    body = text[match.start():match.start(4) - 2]
    if int(match.group(4), 16) != crc16_modbus(body.encode("ascii")):
        return match.group(2), "TR005 checksum mismatch"
    return match.group(2), None


def check_line(line):
    """Returns the text of a line that ends with " C<CRC-16/MODBUS of the text>" (DEVEUI, KEY),
    or None if the checksum is missing or wrong."""
    text, sep, crc = line.rpartition(" C")
    if not sep or not re.fullmatch(r"[0-9A-F]{4}", crc):
        return None
    return text if int(crc, 16) == crc16_modbus(text.encode("ascii", "replace")) else None


def redact(line):
    """The line as it may be shown and logged: if characters were lost on the UART and it may hold
    a part of the key, without its hex digits."""
    rest = line if check_tr005(line)[1] else TR005_RE.sub("", line)
    if SETUP_RE.fullmatch(line) or DEVEUI_RE.fullmatch(check_line(line) or "") or \
            (OTHER_LINE_RE.fullmatch(line) and not re.search(r"KEY|[0-9A-F]{9}", rest)):
        return line
    return re.sub(r"[0-9A-Fa-f]{4,}", "(hidden)", line)


def last_run(lines):
    """Returns the lines of the last run: from the last SETUP line to the end."""
    starts = [i for i, line in enumerate(lines) if line.startswith("SETUP ")]
    return lines[starts[-1]:] if starts else []


def parse_run(lines):
    """Parses one run (DESIGN.md Section 2.1 log format). Returns a dict, with "errors" listing
    everything that makes the log incomplete or inconsistent."""
    run = {"version": None, "uid64": None, "target_mm": None, "test": None, "steps": {},
           "dev_eui": None, "source": None, "key": None, "result": None, "failed": [],
           "watchdog": False, "errors": []}
    errors = run["errors"]

    for line in lines:
        fields = line.split(" ", 2)
        if fields[0] == "SETUP":
            match = SETUP_RE.fullmatch(line)
            if match:
                run["version"], run["uid64"] = match.group(1), match.group(2)
                run["target_mm"], run["test"] = int(match.group(3)), match.group(4)
            else:
                errors.append("SETUP line malformed")
        elif fields[0] == "STEP" and len(fields) >= 3:
            number, rest = int(fields[1]) if fields[1].isdigit() else None, fields[2]
            result, _, details = rest.partition(" ")
            if number is None or result not in ("PASS", "FAIL", "SKIP"):
                errors.append(f"malformed line: {redact(line)}")
                continue
            if number in run["steps"]:
                errors.append(f"step {number} logged twice")
            duration = re.search(r"\[(\d+) ms\]$", details)
            run["steps"][number] = {"result": result, "details": details,
                                    "ms": int(duration.group(1)) if duration else None}
        elif fields[0] == "DEVEUI":
            match = DEVEUI_RE.fullmatch(check_line(line) or "")
            if match:
                run["dev_eui"], run["source"] = match.group(1), match.group(2)
        elif fields[0] == "KEY":
            match = KEY_RE.fullmatch(check_line(line) or "")
            if match:
                run["key"] = match.group(1)
        elif fields[0] == "RESULT":
            verdict = line.split(" ")
            run["result"] = verdict[1] if len(verdict) > 1 else None
            if run["result"] == "FAIL" and len(verdict) > 2:
                if verdict[2] == "watchdog":
                    run["watchdog"] = True
                else:
                    run["failed"] = [int(n) for n in verdict[2].split(",") if n.isdigit()]
        elif line:
            errors.append(f"unexpected line: {redact(line)}")

    if run["version"] is None:
        errors.append("SETUP line missing")
    if run["result"] not in ("PASS", "FAIL"):
        errors.append("RESULT line missing or malformed")
    if run["watchdog"]:
        return run

    missing = [n for n in range(1, STEP_COUNT + 1) if n not in run["steps"]]
    if missing:
        errors.append("steps missing: " + ",".join(map(str, missing)))
    failed = sorted(n for n, s in run["steps"].items() if s["result"] == "FAIL")
    if run["result"] is not None and failed != sorted(run["failed"]):
        errors.append("RESULT does not match the step results")
    if run["result"] == "PASS" and any(s["result"] != "PASS" for s in run["steps"].values()):
        errors.append("RESULT PASS with a step not passed")

    if run["steps"].get(6, {}).get("result") == "PASS":
        if run["dev_eui"] is None:
            errors.append("DEVEUI line missing, malformed or checksum wrong")
        if run["key"] is None:
            errors.append("KEY line missing, malformed or checksum wrong")
    if run["steps"].get(7, {}).get("result") == "PASS":
        tr005_eui, error = check_tr005(run["steps"][7]["details"])
        if error:
            errors.append(f"step 7: {error}")
        elif tr005_eui != run["dev_eui"]:
            errors.append("step 7: TR005 DevEUI differs from the DEVEUI line")
    return run


def build_problems(run):
    """Lists why the setup firmware that produced run is not a production build."""
    problems = []
    if not run["target_mm"]:
        problems.append("no fixture target distance (TARGET 0: step 9 does not check it)")
    if run["test"]:
        problems.append(f"test options {run['test']}")
    if run["version"] == "unknown" or run["version"].endswith("-dirty"):
        problems.append(f"version {run['version']} (uncommitted or unknown source)")
    return problems


# --- Board access -------------------------------------------------------------------------------

def openocd(commands, timeout=120):
    args = list(OPENOCD)
    for command in commands:
        args += ["-c", command]
    try:
        done = subprocess.run(args, capture_output=True, text=True, timeout=timeout)
    except FileNotFoundError as exc:
        raise StationError("openocd not found") from exc
    except subprocess.TimeoutExpired as exc:
        raise StationError("openocd timed out") from exc
    if done.returncode != 0:
        tail = "\n".join(done.stderr.strip().splitlines()[-5:])
        raise StationError(f"openocd failed:\n{tail}")
    return done.stderr


def flash(elf):
    """Programs the setup firmware; OpenOCD erases only the sectors it writes, so RAK's record at
    0x08037000 survives (the image stays below 220 KB, checked at build time)."""
    output = openocd(["reset_config srst_only srst_nogate connect_assert_srst", "init",
                      "reset_config none", f"program {{{elf}}} verify reset exit"])
    if "Verified OK" not in output:
        raise StationError("flash verify failed")


def reset_board():
    openocd(["reset_config none", "init", "reset run", "shutdown"], timeout=30)


def show(line):
    """Prints a received line; the key goes only to the key database."""
    print("KEY (stored in the key database)" if line.startswith("KEY ") else redact(line),
          flush=True)


def capture(port, start_action):
    """Opens the port, calls start_action (flash or reset), and reads and shows lines until a
    RESULT line is followed by QUIET_AFTER_RESULT_S without a new run starting."""
    try:
        import serial  # pyserial; imported here so the tests run without it
    except ImportError as exc:
        raise StationError("pyserial missing (apt install python3-serial)") from exc
    try:
        uart = serial.Serial(port, 115200, timeout=0.2)
    except serial.SerialException as exc:
        raise StationError(f"cannot open {port}: {exc}") from exc
    with uart:
        uart.reset_input_buffer()
        start_action()
        lines, partial = [], b""
        deadline = time.monotonic() + RUN_TIMEOUT_S
        result_time = None
        while time.monotonic() < deadline:
            partial += uart.read(256)
            while b"\n" in partial:
                raw, partial = partial.split(b"\n", 1)
                line = raw.decode("ascii", "replace").strip()
                lines.append(line)
                show(line)
                if line.startswith("RESULT"):
                    result_time = time.monotonic()
                elif line.startswith("SETUP"):
                    result_time = None
            if result_time is not None and time.monotonic() - result_time > QUIET_AFTER_RESULT_S:
                break
    return lines


def capture_run(port, elf):
    """Flashes and captures; retries with a plain reset if the capture is garbled, as the
    debug probe can drop UART characters while it resets the board. Returns everything
    captured, for the stored log (a watchdog failure shows the hung step only in an earlier
    run), and the parsed last run."""
    action, name = functools.partial(flash, elf), "flash"
    captured = []
    for attempt in range(1, CAPTURE_ATTEMPTS + 1):
        lines = capture(port, action)
        captured += [f"# attempt {attempt} ({name})"] + lines
        run = parse_run(last_run(lines))
        if not run["errors"]:
            return captured, run
        print("incomplete log (" + "; ".join(run["errors"][:2]) + "), resetting the board ...",
              flush=True)
        action, name = reset_board, "reset"
    errors = "; ".join(run["errors"][:3]) or "no output"
    raise StationError(f"no complete log after {CAPTURE_ATTEMPTS} attempts: {errors}")


# --- Station records ----------------------------------------------------------------------------

def board_id(run):
    """Names the board: its DevEUI, or its UID64 if step 6 provided no DevEUI."""
    return run["dev_eui"] or f"UID64_{run['uid64']}"


def store(data_dir, lines, run):
    """Stores the log without the KEY line under the board's name, and the key in keys.csv,
    with the run's result: only keys of passed boards are registered."""
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    log_dir = os.path.join(data_dir, "logs", board_id(run))
    os.makedirs(log_dir, exist_ok=True)
    log_path = os.path.join(log_dir, f"{stamp}.log")
    with open(log_path, "w", encoding="ascii", errors="replace") as log:
        log.write(f"# station run {stamp}\n")
        log.writelines(redact(line) + "\n" for line in lines if not line.startswith("KEY "))

    if run["key"]:
        keys_path = os.path.join(data_dir, "keys.csv")
        if os.path.exists(keys_path):
            with open(keys_path, newline="", encoding="ascii") as keys:
                header = next(csv.reader(keys), None)
            if header != KEYS_HEADER:
                raise StationError(f"{keys_path} has other columns ({','.join(header or [])});"
                                   " move it away to start a new one")
        new_file = not os.path.exists(keys_path)
        # The keys are for their owner only, from the start
        with open(keys_path, "a", newline="", encoding="ascii",
                  opener=lambda path, flags: os.open(path, flags, 0o600)) as keys:
            writer = csv.writer(keys)
            if new_file:
                writer.writerow(KEYS_HEADER)
            writer.writerow([run["dev_eui"], run["key"], run["source"], run["uid64"], stamp,
                             run["version"], run["result"]])
    return log_path


# --- Main ---------------------------------------------------------------------------------------

def set_up_board(args):
    """Flashes, checks and stores one board; returns the exit code."""
    if not os.path.exists(args.elf):
        raise StationError(f"setup firmware not found: {args.elf}")

    print("flashing and testing ...", flush=True)
    lines, run = capture_run(args.port, args.elf)

    problems = build_problems(run)
    if problems and not args.dev:
        raise StationError("not a production build: " + "; ".join(problems)
                           + " (--dev accepts it)")
    for problem in problems:
        print(f"WARNING: development build: {problem}")

    log_path = store(args.data_dir, lines, run)
    name = board_id(run)

    if run["result"] == "PASS":
        print(f"{name}: PASS; log {log_path}")
        print("Next: program the operational firmware (DESIGN.md Section 2.4, step 3).")
        return 0
    reason = "watchdog reset" if run["watchdog"] else (
        "failed steps " + ",".join(map(str, run["failed"])))
    print(f"{name}: FAIL ({reason}), to repair; log {log_path}")
    return 1


def main(argv=None):
    parser = argparse.ArgumentParser(description="Entrylens board setup for the production station")
    parser.add_argument("--port", default=DEFAULT_PORT, help="service UART (default %(default)s)")
    parser.add_argument("--elf", default=DEFAULT_ELF, help="setup firmware (default %(default)s)")
    parser.add_argument("--data-dir", default=DEFAULT_DATA_DIR,
                        help="logs and key database (default %(default)s)")
    parser.add_argument("--dev", action="store_true",
                        help="accept a development build of the setup firmware")
    args = parser.parse_args(argv)

    # Every problem that is not the board's ends with exit code 2, never 1 (board failed)
    try:
        return set_up_board(args)
    except StationError as exc:
        print(f"STATION ERROR: {exc}")
    except OSError as exc:
        print(f"STATION ERROR: {exc}")
    except KeyboardInterrupt:
        print("STATION ERROR: interrupted")
    return 2


if __name__ == "__main__":
    sys.exit(main())
