# SPDX-License-Identifier: MPL-2.0
"""Host tests for tracker_display.py. Run: python3 -m unittest discover -s Tests/host"""

import io
import json
import os
import re
import sys
import tempfile
import unittest
from contextlib import redirect_stdout

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "tools"))
import tracker_display  # noqa: E402


def frame_line(n, tracks=(), bg=None, c=(0, 0, 0)):
    h = [0] * 64
    r = [-1] * 64
    for t in tracks:
        z = int(t["cx"] / 10) * 8 + int(t["cy"] / 10)
        h[z], r[z] = t["h"], t["s"]
    frame = {"n": n, "h": h, "r": r, "tr": list(tracks), "c": list(c)}
    if bg is not None:
        frame["bg"] = bg
    return json.dumps(frame, separators=(",", ":"))


TRACK = {"s": 2, "cx": 35, "cy": 52, "h": 1712, "lost": 0}


class ViewTest(unittest.TestCase):
    def test_frame_and_track_line(self):
        view = tracker_display.View()
        screen = view.line(frame_line(0, [TRACK], bg=[2500] * 64))
        self.assertIsNotNone(screen)
        self.assertTrue(any("track[2]" in s and "(3.5,5.2) inner" in s and "h=1712mm" in s
                            for s in screen))
        self.assertEqual(view.bg, [2500] * 64)

    def test_blind_zones_marked(self):
        heights = [0] * 64
        heights[2 * 8 + 5] = -1  # zone row 2, column 5: screen column 2, row 5 below the label
        rows = tracker_display.height_grid_rows(heights, [-1] * 64, "h")
        self.assertEqual([row.count("x") for row in rows], [0, 0, 0, 0, 0, 0, 1, 0, 0])
        plain = re.sub("\033\\[[0-9;]*m", "", rows[6])
        self.assertEqual(plain.split(), [".", ".", "x", ".", ".", ".", ".", "."])
        self.assertEqual("".join(rows).count("."), 63)

    def test_background_kept_and_gaps_counted(self):
        view = tracker_display.View()
        view.line(frame_line(0, bg=[2400] * 64))
        view.line(frame_line(1))
        view.line(frame_line(4))           # frames 2 and 3 lost
        view.line('{"n":5,"h":[1,2')       # cut line, counted by the next gap
        view.line(frame_line(6))
        self.assertEqual(view.bg, [2400] * 64)
        self.assertEqual(view.missing, 3)
        self.assertEqual(view.frames, 4)

    def test_damaged_frames_skipped(self):
        view = tracker_display.View()
        view.line(frame_line(0, bg=[2400] * 64))
        short_bg = json.loads(frame_line(1, bg=[2400] * 64))
        short_bg["bg"] = short_bg["bg"][:63]
        short_h = json.loads(frame_line(2))
        short_h["h"] = short_h["h"][:-1]
        bad_track = json.loads(frame_line(3, [TRACK]))
        del bad_track["tr"][0]["cy"]
        for frame in (short_bg, short_h, bad_track):
            self.assertIsNone(view.line(json.dumps(frame)))
        self.assertIsNone(view.line('{"n":4,"h":[1],"r":"x"}'))
        self.assertIsNone(view.line('{"n":[]}'))
        self.assertEqual(view.bg, [2400] * 64)
        self.assertIsNotNone(view.line(frame_line(6)))
        self.assertEqual(view.missing, 5)  # frames 1 to 5, each counted once

    def test_log_lines_and_passages(self):
        view = tracker_display.View()
        screen = view.line("123s456:Passage inward, height 1712 mm")
        self.assertTrue(any("waiting for the first frame" in s for s in screen))
        self.assertIn("123s456:Passage inward, height 1712 mm", screen)
        self.assertTrue(any("inward -, outward -  faults -" in s for s in screen))
        view.line("123s999:Passage outward, height 1650 mm")
        screen = view.line(frame_line(0, c=(12, 9, 0)))
        self.assertTrue(any("inward 12, outward 9  faults: none" in s for s in screen))
        self.assertTrue(any("Passage outward" in s for s in screen))
        screen = view.line(frame_line(1, c=(12, 9, 0x82)))
        self.assertTrue(any("faults: \033[38;5;196mVL53L8CX, watchdog reset" in s
                            for s in screen))
        screen = view.line(frame_line(1, c=(12, 9, 0x04)))
        self.assertTrue(any("faults: \033[38;5;196mST25DV" in s for s in screen))
        self.assertTrue(any("blind zones: -" in s for s in screen))
        for blind, unclear, text in ((0, 0, "blind zones: 0"), (3, 4499, "blind zones: 3"),
                                     (63, 4500, "blind zones: 63  "
                                      + tracker_display.red("view obstructed"))):
            frame = json.loads(frame_line(1))
            frame.update(bl=blind, ob=unclear)
            self.assertEqual(tracker_display.view_text(frame), text)
        for still, unclear, text in ((431, 0, "still 29 s"), (0, 0, "still 0 s"),
                                     (12, 1800, "obstacle 120 s"), (450, 600, "obstacle 40 s")):
            frame = json.loads(frame_line(1))
            frame.update(st=still, ob=unclear)
            self.assertEqual(tracker_display.still_text(frame), text)
        self.assertEqual([tracker_display.half(cy) for cy in (2.4, 3.4, 4.6)],
                         ["outer", "middle", "inner"])
        bad = json.loads(frame_line(2))
        bad["c"] = [1, 2]
        self.assertIsNone(view.line(json.dumps(bad)))

    def test_log_lines_redraw_last_frame(self):
        view = tracker_display.View()
        view.line(frame_line(7, [TRACK]))
        screen = view.line("130s000:VL53L8CX: no frame, retry 1 in 1 min")
        self.assertTrue(any("frame 7" in s for s in screen))
        self.assertTrue(any("track[2]" in s for s in screen))
        self.assertEqual(screen[-1], "130s000:VL53L8CX: no frame, retry 1 in 1 min")
        for i in range(17):
            screen = view.line(f"log {i}")
        self.assertEqual(screen[-15:], [f"log {i}" for i in range(2, 17)])

    def test_stats_line(self):
        view = tracker_display.View()
        stats = {"frames": 149, "ints": 150, "read_us": [4100, 4300], "track_us": [520, 1470],
                 "log_us": [380, 610], "work_pm": 73, "stack": 1240, "stack_free": 4920,
                 "dropped": 0, "overflows": 0}
        view.line(json.dumps({"stats": stats}, separators=(",", ":")))
        screen = view.line(frame_line(0))
        load = next(s for s in screen if "load:" in s)
        for part in ("cpu 7.3%", "max ms: read 4.3, tracker 1.5, log 0.6", "stack 20%",
                     "1 frames lost"):
            self.assertIn(part, load)
        self.assertNotIn("dropped", load)   # problems appear only when present
        self.assertNotIn("overflows", load)
        self.assertIn("\033[38;5;196m1 frames lost", load)  # shown in red
        view.line('{"stats":{"frames":1')    # cut line
        self.assertEqual(view.missing, 1)

    def test_network_line(self):
        view = tracker_display.View()
        self.assertIn("network: -", view.line(frame_line(0)))
        base = {"frames": 150, "ints": 150, "read_us": [4800, 4800], "track_us": [1500, 1500],
                "log_us": [400, 700], "work_pm": 99, "stack": 1240, "stack_free": 7504,
                "dropped": 0, "overflows": 0, "v5_mv": 4946, "vdda_mv": 3302}
        for net, expected in (
                ({"joined": 0, "ul_s": -1, "dl_s": -1, "no_dl": 0},
                 "network: joining  last uplink never"),
                ({"joined": 1, "ul_s": 45, "dl_s": 300, "no_dl": 3},
                 "network: joined  last uplink 45 s ago  last downlink 5 min ago (3 uplinks since)"),
                ({"joined": 1, "ul_s": 9000, "dl_s": 9000, "no_dl": 2},
                 "network: joined  last uplink 2.5 h ago  last downlink 2.5 h ago (2 uplinks since)")):
            view.line(json.dumps({"stats": dict(base, **net)}))
            self.assertIn(expected, view.line(frame_line(1)))

    def test_voltages_in_status_line(self):
        view = tracker_display.View()
        status = next(s for s in view.line(frame_line(0)) if "load:" in s)
        self.assertTrue(status.startswith("+5V -  load: waiting"))
        base = {"frames": 150, "ints": 150, "read_us": [4800, 4800], "track_us": [1500, 1500],
                "log_us": [400, 700], "work_pm": 99, "stack": 1240, "stack_free": 7504,
                "dropped": 0, "overflows": 0}
        for v5, vdda, expected in ((4946, 3302, "+5V 4.946 V, VDDA 3.302 V"),
                                   (4600, 3300, "\033[38;5;196m+5V 4.600 V"),
                                   (0, 0, "\033[38;5;196m+5V ADC error")):
            view.line(json.dumps({"stats": dict(base, v5_mv=v5, vdda_mv=vdda)}))
            status = next(s for s in view.line(frame_line(1)) if "load:" in s)
            self.assertTrue(status.startswith(expected))

    def test_snapshot_edge_triggered(self):
        with tempfile.TemporaryDirectory() as tmp:
            cwd = os.getcwd()
            os.chdir(tmp)
            try:
                view = tracker_display.View(watch_n=0)
                view.line(frame_line(0, [TRACK]))
                view.line(frame_line(1, [TRACK]))   # still above: no second file
                self.assertEqual(len(os.listdir(tmp)), 1)
                saved = os.listdir(tmp)[0]
                with open(saved) as f:
                    self.assertEqual(json.load(f)["tr"][0]["h"], 1712)
                with redirect_stdout(io.StringIO()):
                    self.assertEqual(tracker_display.main(["-s", saved]), 0)
            finally:
                os.chdir(cwd)


class MainTest(unittest.TestCase):
    def test_the_key_is_neither_shown_nor_recorded(self):
        key = "00112233445566778899AABBCCDDEEFF"
        lines = ["SETUP appsetup-1 UID64 0080E115070443F5 TARGET 100", f"KEY {key} C1234",
                 f"EY {key[2:]} C1234", "RESULT PASS"]
        with tempfile.TemporaryDirectory() as tmp:
            source, record = os.path.join(tmp, "source"), os.path.join(tmp, "record")
            with open(source, "w", encoding="ascii") as f:
                f.write("\n".join(lines) + "\n")
            with redirect_stdout(io.StringIO()) as shown:
                tracker_display.main([source, "--record", record])
            with open(record, encoding="ascii") as f:
                recorded = f.read().splitlines()
        self.assertEqual((recorded[0], recorded[3], len(recorded)), (lines[0], lines[3], 4))
        self.assertNotIn("8899AABB", "".join(recorded) + shown.getvalue())


if __name__ == "__main__":
    unittest.main()
