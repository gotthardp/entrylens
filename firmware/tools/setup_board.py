#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Entrylens board setup for the production station (DESIGN.md Section 2.4, steps 1 - 3).

One command per board: flashes the setup firmware over SWD without a full erase, shows and checks
the UART log, stores the log under the board's DevEUI (or its UID64 if step 6 failed) and moves
the KEY line into the key database. If the board passed, erases it fully, programs the bootloader
and the signed release, sets the boot options and read-out protection level 1, and checks the
result; for this the operator reconnects the board's power twice.

Step 4 (network server registration and join check) is not automated.

Usage: tools/setup_board.py [--port /dev/ttyACM0] [--elf build/Debug/appsetup.elf] [--test-only]
                            [--unprotect] [--dev]
Exit code: 0 pass, 1 board failed, 2 station error (including a refused development build).
"""

import argparse
import csv
import datetime
import functools
import json
import os
import re
import subprocess
import sys
import time

import fw_image

FIRMWARE_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_ELF = os.path.join(FIRMWARE_DIR, "build", "Debug", "appsetup.elf")
DEFAULT_BOOTLOADER = os.path.join(FIRMWARE_DIR, "build", "Release", "appboot.elf")
DEFAULT_RELEASE_DIR = os.path.join(os.path.dirname(FIRMWARE_DIR), "deploy", "releases", "firmware")
RELEASE_KEY = os.path.join(FIRMWARE_DIR, "release.pub")
DEFAULT_DATA_DIR = os.path.expanduser("~/entrylens-station")
DEFAULT_PORT = "/dev/ttyACM0"

OPENOCD = ["openocd", "-f", "interface/cmsis-dap.cfg", "-c", "transport select swd",
           "-f", "target/stm32wlx.cfg"]
# Connects also while the firmware keeps the core busy: holds the board in reset meanwhile
CONNECT = ["reset_config srst_only srst_nogate connect_assert_srst", "init", "reset_config none"]

SLOT_ADDR = 0x0800A000    # the application slot: the image's header, then the firmware
FLASH_ADDR = 0x08000000
FLASH_OPTR = 0x58004020   # option bytes; OpenOCD addresses them by the offset 0x20
OPTR_BOOT_MASK = 0x0C000000   # nBOOT0 (bit 27) and nSWBOOT0 (bit 26)
OPTR_BOOT_FLASH = 0x08000000  # nBOOT0 = 1, nSWBOOT0 = 0: always start from the main flash

STEP_COUNT = 9            # step 10 is the LED result
# The steps take at most 25.3 s; a hung step adds up to 32.8 s until the watchdog reset
RUN_TIMEOUT_S = 70
QUIET_AFTER_RESULT_S = 4  # the probe may reset the board again after flashing
CAPTURE_ATTEMPTS = 3
START_TIMEOUT_S = 120     # for the operator to reconnect the power

KEYS_HEADER = ["dev_eui", "app_key", "dev_eui_source", "uid64", "time", "appsetup_version",
               "result"]

SETUP_RE = re.compile(r"SETUP (\S+) UID64 ([0-9A-F]{16}) TARGET (\d+)(?: TEST (\S+))?")
DEVEUI_RE = re.compile(r"DEVEUI ([0-9A-F]{16}) (RAK|UID64)")
KEY_RE = re.compile(r"KEY ([0-9A-F]{32})")
# The other lines when complete: what is lost before the KEY line joins a step's to it, without the
# step's end
OTHER_LINE_RE = re.compile(r"STEP \d (PASS|FAIL) .*\[\d+ ms\]|STEP \d SKIP"
                           r"|RESULT (PASS|FAIL [\d,]+|FAIL watchdog)|# attempt \d+ \(\w+\)")
START_RE = re.compile(r"Entrylens (\S+)(?: \(.*)?")  # the operational firmware at its start
TR005_RE = re.compile(r"LW:D0:([0-9A-F]{16}):([0-9A-F]{16}):([0-9A-F]{8}):C([0-9A-F]{4})")


class StationError(Exception):
    """A problem of the station (probe, port, files), not of the board."""


class BoardError(Exception):
    """A tested board that does not work as programmed."""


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
    output = openocd(CONNECT + [f"program {{{elf}}} verify reset exit"])
    if "Verified OK" not in output:
        raise StationError("flash verify failed")


def reset_board():
    openocd(["reset_config none", "init", "reset run", "shutdown"], timeout=30)


def show(line):
    """Prints a received line; the key goes only to the key database."""
    print("KEY (stored in the key database)" if line.startswith("KEY ") else redact(line),
          flush=True)


def open_port(port):
    try:
        import serial  # pyserial; imported here so the tests run without it
    except ImportError as exc:
        raise StationError("pyserial missing (apt install python3-serial)") from exc
    try:
        uart = serial.Serial(port, 115200, timeout=0.2)
    except serial.SerialException as exc:
        raise StationError(f"cannot open {port}: {exc}") from exc
    uart.reset_input_buffer()
    return uart


def capture(port, start_action):
    """Opens the port, calls start_action (flash or reset), and reads and shows lines until a
    RESULT line is followed by QUIET_AFTER_RESULT_S without a new run starting."""
    with open_port(port) as uart:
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


# --- Programming (DESIGN.md Section 2.4, step 3) ------------------------------------------------

def load_release(release_dir, bootloader, public_path, dev):
    """Checks the release and the bootloader before a board is touched. Returns the release's
    version and the path of its signed image."""
    try:
        with open(os.path.join(release_dir, "index.json"), encoding="utf-8") as f:
            version = json.load(f)["version"]
        path = os.path.join(release_dir, f"entrylens-{version}.bin")
        image = fw_image.read_file(path)
        boot = fw_image.read_file(bootloader)
        public_key = fw_image.load_public_key(public_path)
        key = fw_image.public_bytes(public_key)
        image_version, binary = fw_image.parse_image(image)
        fw_image.check_signature(image, public_key)
        development = fw_image.is_development_key(public_key)
    except FileNotFoundError as exc:
        raise StationError(f"{exc.filename} not found: make a release first (README.md)") from exc
    except ImportError as exc:
        raise StationError("cryptography missing (apt install python3-cryptography)") from exc
    except (ValueError, KeyError) as exc:
        raise StationError(f"release in {release_dir}: {exc}") from exc

    if image_version != version:
        raise StationError(f"{path} is version {image_version}")
    # With another key the sensor would accept updates but never install them, or refuse them
    for name, data in (("bootloader", boot), ("firmware", binary)):
        if key not in data:
            raise StationError(f"the {name} checks updates with another key than {public_path}")

    problems = []
    if development:
        problems.append("signed with the development key")
    if not re.fullmatch(fw_image.RELEASE_VERSION, version):
        problems.append(f"version {version} is not a release")
    if any(mark in binary for mark in fw_image.DEVELOPMENT_MARKS):
        problems.append("the firmware is a development or test build")
    if b"\0" + version.encode("ascii") + b"\0" not in boot:
        problems.append(f"the bootloader is not from the build of {version}")
    if problems and not dev:
        raise StationError("not a production release: " + "; ".join(problems)
                           + " (--dev accepts it)")
    for problem in problems:
        print(f"WARNING: development release: {problem}")
    return version, path


def read_options():
    """Returns the option register, and whether the flash can be read over SWD."""
    output = openocd(["reset_config none", "init",
                      f"echo \"OPTR [read_memory {FLASH_OPTR:#x} 32 1]\"",
                      f"if {{[catch {{read_memory {FLASH_ADDR:#x} 32 1}}]}} "
                      "{echo \"FLASH refused\"} else {echo \"FLASH readable\"}",
                      "shutdown"], timeout=30)
    optr = re.search(r"^OPTR (0x[0-9a-fA-F]+)", output, re.MULTILINE)
    flash_read = re.search(r"^FLASH (refused|readable)", output, re.MULTILINE)
    if not optr or not flash_read:
        raise StationError("cannot read the option bytes")
    return int(optr.group(1), 16), flash_read.group(1) == "readable"


def protection_level(optr):
    return {0xAA: 0, 0xCC: 2}.get(optr & 0xFF, 1)


def unprotect():
    """Returns to protection level 0; the MCU erases its flash with it."""
    openocd(CONNECT + ["reset halt", "stm32l4x unlock 0", "stm32l4x option_load 0", "shutdown"])
    if protection_level(read_options()[0]) != 0:
        raise StationError("the board is still protected: reconnect its power and run again")


def program(bootloader, image):
    """Erases the MCU's flash, programs both images and sets the option bytes; the protection
    last, after both were verified. The options take effect when the power is reconnected; until
    then the core stays halted, so the firmware's start shows that it was."""
    output = openocd(CONNECT + [
        "reset halt", "stm32l4x mass_erase 0",
        f"program {{{bootloader}}} verify", f"program {{{image}}} verify {SLOT_ADDR:#x}",
        f"stm32l4x option_write 0 0x20 {OPTR_BOOT_FLASH:#x} {OPTR_BOOT_MASK:#x}",
        "stm32l4x lock 0", "shutdown"])
    if output.count("Verified OK") != 2:
        raise StationError("flash verify failed")


def wait_for_start(port, version):
    """Asks the operator to reconnect the power, and waits until the firmware logs version."""
    seen = None
    with open_port(port) as uart:
        print(f">>> Disconnect the board's power and connect it again (within {START_TIMEOUT_S} s)",
              flush=True)
        partial = b""
        deadline = time.monotonic() + START_TIMEOUT_S
        while time.monotonic() < deadline:
            partial += uart.read(256)
            while b"\n" in partial:
                raw, partial = partial.split(b"\n", 1)
                match = START_RE.fullmatch(raw.decode("ascii", "replace").strip())
                if match:
                    seen = match.group(1)
                    if seen == version:
                        print(f"the firmware {version} started", flush=True)
                        return
    # A line garbled on the UART does not count, as the operator can reconnect the power again
    raise BoardError(f"the firmware reports version {seen} instead of {version}" if seen else
                     "the firmware did not start, or the power was not reconnected")


def check_options():
    """Checks the option bytes the board has loaded, and that they protect the flash."""
    optr, readable = read_options()
    if optr & OPTR_BOOT_MASK != OPTR_BOOT_FLASH:
        raise BoardError(f"wrong boot options (OPTR {optr:#010x})")
    if protection_level(optr) != 1:
        raise BoardError(f"protection level {protection_level(optr)} instead of 1")
    if readable:
        raise BoardError("the flash can still be read over SWD, or the power was not "
                         "reconnected")


def finish_board(args, version, image):
    """Step 3 for a board that passed the test."""
    print(f"programming {version} ...", flush=True)
    program(args.bootloader, image)
    wait_for_start(args.port, version)
    check_options()
    # The debugger's connection to a protected MCU stops its firmware until the next power-up
    wait_for_start(args.port, version)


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


def append_log(log_path, text):
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    with open(log_path, "a", encoding="ascii", errors="replace") as log:
        log.write(f"# {stamp} {' '.join(text.split())}\n")


# --- Main ---------------------------------------------------------------------------------------

def set_up_board(args):
    """Flashes, checks and stores one board; returns the exit code."""
    if not os.path.exists(args.elf):
        raise StationError(f"setup firmware not found: {args.elf}")
    if not args.test_only:
        public = args.public or (fw_image.DEV_PUBLIC_KEY if args.dev else RELEASE_KEY)
        version, image = load_release(args.release_dir, args.bootloader, public, args.dev)

    level = protection_level(read_options()[0])
    if level == 2:
        raise StationError("the board is permanently protected (level 2)")
    if level != 0 and not args.unprotect:
        raise StationError("the board is already protected: --unprotect erases its flash and "
                           "sets it up again")
    if level != 0:
        print("removing the protection ...", flush=True)
        unprotect()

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

    if run["result"] != "PASS":
        reason = "watchdog reset" if run["watchdog"] else (
            "failed steps " + ",".join(map(str, run["failed"])))
        print(f"{name}: FAIL ({reason}), to repair; log {log_path}")
        return 1
    if args.test_only:
        print(f"{name}: test PASS, not programmed; log {log_path}")
        return 0

    try:
        finish_board(args, version, image)
    except BoardError as exc:
        append_log(log_path, f"programming {version}: FAIL {exc}")
        print(f"{name}: FAIL ({exc}); log {log_path}")
        return 1
    except (StationError, OSError, KeyboardInterrupt) as exc:
        append_log(log_path, f"programming {version}: not finished: {exc or 'interrupted'}")
        print(f"{name}: not finished, run again; log {log_path}")
        raise
    append_log(log_path, f"programming {version}: PASS")
    print(f"{name}: PASS, programmed with {version}; log {log_path}")
    if args.dev:
        print("WARNING: set up with --dev: for tests only, not for the museum")
    print("Next: register it on the network server (DESIGN.md Section 2.4, step 4).")
    if "config kept" in run["steps"][6]["details"]:
        print("It was set up before: if it has joined, flush its DevNonces in ChirpStack.")
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description="Entrylens board setup for the production station")
    parser.add_argument("--port", default=DEFAULT_PORT, help="service UART (default %(default)s)")
    parser.add_argument("--elf", default=DEFAULT_ELF, help="setup firmware (default %(default)s)")
    parser.add_argument("--bootloader", default=DEFAULT_BOOTLOADER,
                        help="bootloader of the release build (default %(default)s)")
    parser.add_argument("--release-dir", default=DEFAULT_RELEASE_DIR,
                        help="folder of the signed release (default %(default)s)")
    parser.add_argument("--public", help="public key of the release (default release.pub, with "
                        "--dev dev.pub)")
    parser.add_argument("--data-dir", default=DEFAULT_DATA_DIR,
                        help="logs and key database (default %(default)s)")
    parser.add_argument("--dev", action="store_true",
                        help="accept development builds and the development key")
    parser.add_argument("--test-only", action="store_true",
                        help="stop after the test, without programming the operational firmware")
    parser.add_argument("--unprotect", action="store_true",
                        help="set up a protected board again; erases its flash first")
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
