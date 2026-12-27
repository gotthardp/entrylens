#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Entrylens tracker display: live terminal view of the tracker's JSON lines (TRACKER.md).

Needs a development build (cmake -DDEVELOPMENT=ON). Shows two 8x8 grids, the height above the
background coloured by track and the background distance, one line per active track, and the
device's last log lines (passages among them), read from the service UART or a recording.

Usage:
  tracker_display.py [SOURCE]              live from a serial port (default /dev/ttyACM0; COM5 on
                                           Windows), or replay of a recorded file at 15 Hz
  tracker_display.py SOURCE --record FILE  also write every received line to FILE
  tracker_display.py SOURCE -w N           save snapshot_YYYYMMDD_HHMMSS.json whenever the
                                           active track count exceeds N (edge-triggered)
  tracker_display.py -s FILE               render a saved snapshot (one JSON line) and exit

The serial port needs pyserial (apt install python3-serial, or pip install pyserial). Through
usbipd about 0.5 % of the lines are lost; on Windows with the probe detached from WSL none.
"""

import argparse
import json
import os
import re
import sys
import time

DEFAULT_PORT = "COM5" if os.name == "nt" else "/dev/ttyACM0"
BAUD = 115200
FRAME_S = 1 / 15
MAX_DIST_MM = 3000      # distance colour scale
MAX_HEIGHT_MM = 800     # height brightness scale
INWARD_AT_HIGH_COLUMNS = True   # as in App/tracker.c
LOG_LINES = 15
V5_MIN_MV, V5_MAX_MV = 4750, 5250   # +5V input range, as in the setup firmware
FAULTS = {0: "NOR", 1: "VL53L8CX", 2: "ST25DV", 7: "watchdog reset"}  # DESIGN.md Section 4.4
OBSTACLE_FRAMES = 4500  # as BG_OBSTACLE_FRAMES in App/tracker.c: then the view is obstructed

RESET = "\033[0m"
GAP = "      "

# Track colour palettes, one per track slot, 5 brightness levels each (index 4 = brightest).
_PALETTES = [
    ["\033[38;5;22m", "\033[38;5;28m", "\033[38;5;34m", "\033[38;5;40m", "\033[38;5;46m"],     # green
    ["\033[38;5;17m", "\033[38;5;18m", "\033[38;5;19m", "\033[38;5;20m", "\033[38;5;21m"],     # blue
    ["\033[38;5;53m", "\033[38;5;90m", "\033[38;5;127m", "\033[38;5;164m", "\033[38;5;201m"],  # magenta
    ["\033[38;5;94m", "\033[38;5;130m", "\033[38;5;166m", "\033[38;5;172m", "\033[38;5;208m"],  # orange
    ["\033[38;5;23m", "\033[38;5;30m", "\033[38;5;37m", "\033[38;5;44m", "\033[38;5;51m"],     # cyan
    ["\033[38;5;58m", "\033[38;5;100m", "\033[38;5;142m", "\033[38;5;184m", "\033[38;5;226m"],  # yellow
    ["\033[38;5;54m", "\033[38;5;55m", "\033[38;5;91m", "\033[38;5;128m", "\033[38;5;129m"],   # violet
    ["\033[38;5;52m", "\033[38;5;88m", "\033[38;5;124m", "\033[38;5;160m", "\033[38;5;196m"],  # red
]
_TRACK_COLORS = [p[4] for p in _PALETTES]
# Gray ramp for zones without a track (unassigned or boundary)
_GRAY_LEVELS = ["\033[38;5;240m", "\033[38;5;245m", "\033[38;5;250m", "\033[38;5;253m",
                "\033[38;5;255m"]


def red(text):
    """Text in red, for problems."""
    return f"\033[38;5;196m{text}{RESET}"


def _height_level(h, max_mm=MAX_HEIGHT_MM):
    return round(min(max(h, 0) / max_mm, 1.0) * 4)


def track_height_color(track_id, h):
    """Hue by track, intensity by height; gray without a track."""
    level = _height_level(h)
    if track_id < 0:
        return _GRAY_LEVELS[level]
    return _PALETTES[track_id % len(_PALETTES)][level]


def dist_color(d, max_mm=MAX_DIST_MM):
    """Red (close) to blue (far); gray for none."""
    if d < 0:
        return "\033[38;5;240m"
    ratio = min(d / max_mm, 1.0)
    return f"\033[38;5;{16 + 36 * round((1 - ratio) * 5) + round(ratio * 5)}m"


def height_grid_rows(heights, regions, label, width=4):
    """Screen rows are zone columns (the crossing axis), screen columns are zone rows. A red x is a
    zone without a valid reading in this frame."""
    rows = [f"{label:<44}"]
    for col in range(8):
        parts = []
        for row in range(8):
            z = row * 8 + col
            h = heights[z]
            if h < 0:
                parts.append(red(" " * (width - 1) + "x"))
                continue
            cell = f"{int(h):{width}d}" if h > 0 else " " * (width - 1) + "."
            parts.append(f"{track_height_color(regions[z], h)}{cell}{RESET}")
        rows.append(" ".join(parts))
    return rows


def dist_grid_rows(values, label, width=4):
    rows = [f"{label:<44}"]
    for col in range(8):
        parts = []
        for row in range(8):
            d = values[row * 8 + col] if values else -1
            cell = f"{d:{width}d}" if d > 0 else " " * (width - 1) + "."
            parts.append(f"{dist_color(d)}{cell}{RESET}")
        rows.append(" ".join(parts))
    return rows


def half(cy):
    if abs(cy - 3.5) < 1.0:  # the margin, where a track stays in its half (TRACKER.md Section 7)
        return "middle"
    inner = (cy >= 3.5) if INWARD_AT_HIGH_COLUMNS else (cy < 3.5)  # zone centres are 0 to 7
    return "inner" if inner else "outer"


STACK_WARN_PCT = 75


def load_line(stats):
    """One status line from a stats line (TRACKER.md Section 9): CPU share, the longest read,
    tracker and log times, stack use as a share of the RAM it can grow into; problems only when
    present, in red."""
    stack_pct = round(100 * stats["stack"] / max(1, stats["stack"] + stats["stack_free"]))
    stack = f"stack {stack_pct}%"
    parts = [f"load: cpu {stats['work_pm'] / 10:.1f}%",
             f"max ms: read {stats['read_us'][1] / 1000:.1f}, tracker"
             f" {stats['track_us'][1] / 1000:.1f}, log {stats['log_us'][1] / 1000:.1f}",
             red(stack) if stack_pct > STACK_WARN_PCT else stack]
    lost = stats["ints"] - stats["frames"]
    if lost > 0:
        parts.append(red(f"{lost} frames lost"))
    if stats["dropped"] > 0:
        parts.append(red(f"{stats['dropped']} lines dropped"))
    if stats["overflows"] > 0:
        parts.append(red(f"{stats['overflows']} pair overflows"))
    return "  ".join(parts)


def counters_text(frame):
    """The device's passage counters and fault bits from a frame line; faults in red."""
    if frame is None or "c" not in frame:
        return "inward -, outward -  faults -"
    inward, outward, faults = frame["c"]
    if faults == 0:
        names = "none"
    else:
        names = red(", ".join(FAULTS.get(bit, f"bit {bit}") for bit in range(8)
                              if faults & (1 << bit)))
    return f"inward {inward}, outward {outward}  faults: {names}"


def view_text(frame):
    """What the uplinks report of the view (DESIGN.md Section 4.4): the blind zones, here of the
    last 10 s, and in red when it is obstructed."""
    if frame is None or "bl" not in frame:
        return "blind zones: -"
    text = f"blind zones: {frame['bl']}"
    if frame.get("ob", 0) >= OBSTACLE_FRAMES:
        text += "  " + red("view obstructed")
    return text


def still_text(frame):
    """How long the image has been still, up to 60 s: then the background follows it. While it
    is not clear, for how long instead, up to 300 s, when it is obstructed (TRACKER.md 4.1)."""
    if frame is None or "st" not in frame:
        return "still -"
    if frame.get("ob", 0) > 0:
        return f"obstacle {frame['ob'] / 15:.0f} s"
    return f"still {frame['st'] / 15:.0f} s"


def age_text(seconds):
    """A time since an event, as seconds, minutes or hours; -1 for never."""
    if seconds < 0:
        return "never"
    if seconds < 120:
        return f"{seconds} s ago"
    if seconds < 7200:
        return f"{seconds // 60} min ago"
    return f"{seconds / 3600:.1f} h ago"


def network_text(stats):
    """Network state from a stats line: joined or joining, the last uplink and downlink, and the
    uplinks since the last downlink (the device rejoins after 96)."""
    if stats is None or "joined" not in stats:
        return "network: -"
    if not stats["joined"]:
        return f"network: joining  last uplink {age_text(stats['ul_s'])}"
    return (f"network: joined  last uplink {age_text(stats['ul_s'])}"
            f"  last downlink {age_text(stats['dl_s'])} ({stats['no_dl']} uplinks since)")


def voltage_text(stats):
    """+5V and VDDA from a stats line; +5V in red outside its range or on an ADC error."""
    if stats is None or "v5_mv" not in stats:
        return "+5V -"
    v5, vdda = stats["v5_mv"], stats.get("vdda_mv", 0)
    if v5 == 0:
        return red("+5V ADC error")
    text = f"+5V {v5 / 1000:.3f} V"
    if not V5_MIN_MV <= v5 <= V5_MAX_MV:
        text = red(text)
    return f"{text}, VDDA {vdda / 1000:.3f} V"


def render(frame, bg, status=(), log=()):
    """Lines of text for one frame; bg is the last background received (None before)."""
    lines = []
    h_rows = height_grid_rows(frame["h"], frame["r"], "height above background (mm), by track")
    b_rows = dist_grid_rows(bg, "background distance (mm)")
    lines += [GAP.join(pair) for pair in zip(h_rows, b_rows)]
    lines.append("")
    for tr in frame.get("tr", []):
        t = tr["s"]
        cx, cy = tr["cx"] / 10, tr["cy"] / 10
        extra = f"  lost={tr['lost']}" if tr.get("lost", 0) > 0 else ""
        color = _TRACK_COLORS[t % len(_TRACK_COLORS)]
        lines.append(f"{color}track[{t}]{RESET} ({cx:.1f},{cy:.1f}) {half(cy)}  h={tr['h']}mm{extra}")
    if frame.get("tr"):
        lines.append("")  # one empty line below the grids, and below the track lines if any
    lines += list(status)
    if log:
        lines.append("")  # one empty line between the status and the log
    lines += list(log)  # oldest first, newest at the bottom, as on a console
    return lines


def valid_frame(frame):
    """True if a parsed frame line is complete; usbipd can drop bytes inside a line and still
    leave valid JSON, e.g. an array with fewer than 64 values."""
    def ints(values, count):
        return (isinstance(values, list) and len(values) == count
                and all(isinstance(v, int) for v in values))
    try:
        return (isinstance(frame["n"], int) and ints(frame["h"], 64) and ints(frame["r"], 64)
                and ("bg" not in frame or ints(frame["bg"], 64))
                and ("c" not in frame or ints(frame["c"], 3))
                and isinstance(frame.get("st", 0), int)
                and isinstance(frame.get("ob", 0), int)
                and isinstance(frame.get("bl", 0), int)
                and isinstance(frame.get("tr", []), list)
                and all(isinstance(t, dict) and ints([t["s"], t["cx"], t["cy"], t["h"]], 4)
                        and isinstance(t.get("lost", 0), int) for t in frame.get("tr", [])))
    except (KeyError, TypeError):
        return False


class View:
    """Keeps the state across lines: last background, frame gaps, log lines, snapshots."""

    def __init__(self, watch_n=None):
        self.bg = None
        self.last_n = None
        self.missing = 0
        self.frames = 0
        self.log = []
        self.watch_n = watch_n
        self.armed = True
        self.load = "load: waiting for the first stats line (every 10 s)"
        self.stats = None  # last stats line, for the supply voltages
        self.frame = None  # last frame, redrawn when a log or stats line arrives

    def line(self, text):
        """Handles one received line; returns screen lines to show, or None."""
        text = text.strip()
        if not text:
            return None
        if text.startswith('{"stats"'):
            try:
                stats = json.loads(text)["stats"]
                self.load = load_line(stats)
                self.stats = stats
            except (ValueError, KeyError, TypeError, IndexError):
                self.missing += 1
            return self.screen()
        if not text.startswith('{"n"'):
            self.log = (self.log + [text])[-LOG_LINES:]
            return self.screen()
        try:
            frame = json.loads(text)
        except ValueError:
            frame = None
        if not isinstance(frame, dict) or not valid_frame(frame):
            return None  # counted as a gap when the next good frame arrives
        n = frame["n"]
        if self.last_n is not None and n > self.last_n + 1:
            self.missing += n - self.last_n - 1
        self.last_n = n
        self.frames += 1
        if "bg" in frame:
            self.bg = frame["bg"]
        self.frame = frame
        self.snapshot(frame)
        return self.screen()

    def screen(self):
        """Screen lines: the last frame, or a note before the first, then status, load and log."""
        n = self.frame["n"] if self.frame else "-"
        status = f"frame {n}  {counters_text(self.frame)}  {view_text(self.frame)}  " \
                 f"{still_text(self.frame)}  lines lost: {self.missing}"
        load = f"{voltage_text(self.stats)}  {self.load}"
        if self.frame is None:
            return (["waiting for the first frame (development build ranging)", "", status,
                     network_text(self.stats), load] + ([""] if self.log else []) + self.log)
        return render(self.frame, self.bg, [status, network_text(self.stats), load], self.log)

    def snapshot(self, frame):
        if self.watch_n is None:
            return
        count = len(frame.get("tr", []))
        if count > self.watch_n and self.armed:
            self.armed = False
            saved = dict(frame)
            if self.bg is not None:
                saved["bg"] = self.bg
            name = "snapshot_" + time.strftime("%Y%m%d_%H%M%S") + ".json"
            with open(name, "w") as f:
                json.dump(saved, f)
            self.log = (self.log + [f"saved {name} ({count} tracks)"])[-LOG_LINES:]
        elif count <= self.watch_n:
            self.armed = True


def enable_ansi():
    """Lets the Windows console interpret the colour and screen escape codes: it shows them as
    text unless virtual terminal processing is on, which Python leaves off. Nothing elsewhere."""
    if os.name != "nt":
        return
    import ctypes
    kernel32 = ctypes.windll.kernel32
    handle = kernel32.GetStdHandle(-11)  # STD_OUTPUT_HANDLE
    mode = ctypes.c_uint32()
    if kernel32.GetConsoleMode(handle, ctypes.byref(mode)):  # fails when redirected: no console
        kernel32.SetConsoleMode(handle, mode.value | 0x0004)  # ENABLE_VIRTUAL_TERMINAL_PROCESSING


def show(lines):
    print("\033[2J\033[H" + "\n".join(lines), end="", flush=True)


def lines_from_port(port):
    try:
        import serial  # pyserial; imported here so the tests run without it
    except ImportError:
        sys.exit("pyserial missing (apt install python3-serial, or pip install pyserial)")
    try:
        uart = serial.Serial(port, BAUD, timeout=0.2)
    except serial.SerialException as exc:
        sys.exit(f"cannot open {port}: {exc}")
    partial = b""
    with uart:
        while True:
            partial += uart.read(4096)
            while b"\n" in partial:
                raw, partial = partial.split(b"\n", 1)
                yield raw.decode("ascii", "backslashreplace")


def lines_from_file(path):
    """Replays a recording; JSON lines at 15 Hz, others at once."""
    with open(path, "rb") as f:
        for raw in f:
            text = raw.decode("ascii", "backslashreplace")
            if text.startswith('{"n"'):
                time.sleep(FRAME_S)
            yield text


def without_key(text):
    """text, but not a line that may hold the LoRaWAN key, which the setup firmware logs for the
    production station (setup_board.py)."""
    if re.search(r"KEY |[0-9A-F]{17}", text):
        return "(a line with the LoRaWAN key: the board runs the setup firmware)"
    return text


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("source", nargs="?", default=DEFAULT_PORT,
                        help=f"serial port or recorded file (default {DEFAULT_PORT})")
    parser.add_argument("-s", "--snapshot", metavar="FILE", help="render a saved snapshot and exit")
    parser.add_argument("-w", "--watch", type=int, metavar="N",
                        help="save a snapshot whenever more than N tracks are active")
    parser.add_argument("--record", metavar="FILE", help="also write every received line to FILE, but not a key")
    args = parser.parse_args(argv)
    enable_ansi()

    if args.snapshot:
        with open(args.snapshot) as f:
            frame = json.loads(f.readline())
        print("\n".join(render(frame, frame.get("bg"))))
        return 0

    view = View(args.watch)
    source = (lines_from_file(args.source) if os.path.isfile(args.source)
              else lines_from_port(args.source))
    record = open(args.record, "a", newline="") if args.record else None
    try:
        for text in map(without_key, source):
            if record:
                record.write(text.rstrip("\r\n") + "\n")
            screen = view.line(text)
            if screen is not None:
                show(screen)
    except KeyboardInterrupt:
        pass
    finally:
        if record:
            record.close()
    print(f"\n{view.frames} frames, {view.missing} lines lost")
    return 0


if __name__ == "__main__":
    sys.exit(main())
