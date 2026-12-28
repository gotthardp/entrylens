# Tracker algorithm

How `App/tracker.c` turns VL53L8CX frames into passages.

## 1. Problem

The sensor gives an 8x8 grid of distances at 15 Hz. The tracker decides whether a person walked
in or out. Three sub-problems:

1. Background subtraction: remove the static scene: the floor and objects left in view.
2. Segmentation: find each person in the height map.
3. Passage logic: decide inward or outward, ignoring people who turn back.

## 2. Sensor settings

Set in `Board/tof.c`:

| Setting | Value | Why |
|---|---|---|
| Resolution, rate | 8x8, 15 Hz | |
| Targets per zone | 2 | the floor seen around a person (CMake sets `VL53L8CX_NB_TARGET_PER_ZONE`) |
| Target order | closest first | a head in front of the floor, not the strongest reflector |
| Sharpener | 20 % | less bleed of a near target into neighbouring zones |
| Temperature calibration | every 60 s | by the sensor itself, every 900 frames; otherwise only when ranging starts, and it ranges for weeks (UM3109 Section 4.16) |
| Outputs | target count, distance, status | the only ones the tracker reads; 520 instead of 2092 bytes per frame over I2C (CMake sets the `VL53L8CX_DISABLE_*` options). Sigma, ambient and signal were tried and are too noisy to use |

A target is valid with status 5 or 9.

## 3. Coordinates and orientation

Zone `z` has row `z / 8` (X, along the doorway) and column `z % 8` (Y, the crossing axis).
Columns 0-3 are the outer half, 4-7 the inner half. Positions count from zone centre to zone
centre, 0 to 7, so the midline is at 3.5: a position is in the inner half when `cy >= 3.5`.
`INWARD_AT_HIGH_COLUMNS` in `App/tracker.c` (and in `tracker_display.py`) is 1, which matches the
board; 0 swaps the halves.

## 4. Background and height map

### 4.1 Background

The background of a zone is the distance to what stays below the sensor: the floor, or an object
left there. It is learnt from the zone's readings, each the closest valid target of a frame, as in
the height map (Section 4.2): so what stays in view gets a height of 0, also an object that fills
only part of a zone. A frame without a valid target leaves the zone out; the uplinks report the
zones without one in more than a third of the frames as blind (DESIGN.md Section 4.4).

The readings of a surface at rest are assumed to stay within 150 mm, without flicker. The
**mid-point** of a zone is the moving average of its last 15 readings (1 s, `BG_AVERAGE`), and its
**noise interval** reaches 75 mm to either side (`BG_NOISE_MM`). A single reading outside it is
stray: it is ignored, also in the average, which the first reading of a person stepping in would
otherwise pull closer. The second in a row counts.

- **Start-up**: the first reading of a zone is its background, and after 15 readings their
  mid-point, as a single reading can be off by most of the noise interval.
- **Still image**: once all zones have stayed within their noise intervals for 1 min
  (`BG_STILL_FRAMES`), the background follows their mid-points in every frame, until a zone leaves
  its noise interval.
- **Farther zone**: when the last 15 readings of a zone (`BG_FARTHER_FRAMES`) are all more than
  75 mm farther than its background, their mid-point becomes its background, whatever the other
  zones do. This is safe, as people only make readings closer.
- **Obstacle**: the image is clear when all zones have stayed within 75 mm of their background for
  2 s (`BG_CLEAR_FRAMES`), single readings again ignored. When it has not been clear for 5 min
  (`BG_OBSTACLE_FRAMES`), the view is reported as obstructed (DESIGN.md Section 4.4), until it is
  clear.

What this means for what is in view:

- A person walking through ends the still image, and the minute starts again; the background stays.
- A person standing still is not learnt, as the edges flicker between the person and the floor. The
  view is obstructed after 5 min.
- An object at rest is learnt after 1 min, without a report. Until then it can hold a track, which
  does not count, as it stays in its half (Section 7).
- A flickering object is never learnt, and the view is obstructed after 5 min. The 2 s of a clear
  image are for this case, as now and then no zone shows the object for a frame.
- When a learnt object leaves, or a person in view at start-up, the background is corrected after
  1 s, as the zones read farther.

### 4.2 Height map

```
h = bg - distance
```

`distance` is the closest valid target: with a person in the zone, the top of the head. The
sensor is on the ceiling, so a closer return means a taller object: a 1.7 m tall person in a
2.5 m room is at about 800 mm, a height of about 1700 mm. An empty zone has `h` of about 0.
Negative values, and zones without a valid target, are taken as 0.

### 4.3 Temporal min/max filter

Each zone is filtered over its current and previous raw height:

```
filtered = min(h[n], h[n-1])   if h[n] < 500 mm   (MIN_PERSON_HEIGHT)
         = max(h[n], h[n-1])   otherwise
```

- At or above 500 mm (person), the maximum keeps the height through a one-frame dip that stays above
  500 mm.
- Below 500 mm (background), the minimum only calms the display: these zones do not take part in the
  segmentation.

The filter does not decide which zones take part: a one-frame spike above 500 mm passes, and a zone
that drops below 500 mm for a frame is out for that frame. Noise is held back by the minimum size of
a component (Section 5), gaps by the lost frames of a track (Section 6). Both inputs are raw
heights, so a high one lasts at most one extra frame.

## 5. Segmentation

Only zones with a filtered height of at least 500 mm (`MIN_PERSON_HEIGHT`) take part.

1. **Sort**: active zones by descending height (insertion sort).
2. **Union-Find, stopping at saddles**: activate zones highest first. For each, collect the
   distinct components of its active, non-saddle 8-neighbours:
   - none: a new component (an isolated peak);
   - one: join it (basin growth);
   - two or more: the zone is a saddle, joins none, and its height is recorded for each
     component pair not recorded yet.

   As the sweep descends, two components first meet at their highest connection. This is the
   saddle height for step 4; later, lower encounters do not change it.
3. **Peaks**: the peak height of each component; a saddle zone is one of its own.
4. **Prominence merge**: for each recorded pair, from the highest saddle down,
   `prominence = min(peak C, peak D) - saddle height`. A pair under 150 mm (`MIN_PROMINENCE`)
   looks like one bumpy surface rather than two heads, i.e. one person split by sensor noise, and
   is merged. The merged component keeps the higher peak for the next pairs: so a bump between two
   persons, such as a bag at the shoulder, goes to one of them and does not join the two.
   Components still under 4 zones (`MIN_COMPONENT_SIZE`) are then taken as noise.
5. **Watershed**: the zones of the components of at least 4 zones form the regions. The other
   active zones (saddles and small components), highest first, take the region of their assigned
   neighbours: one region joins it, several make a boundary, none leaves it unassigned. So a
   saddle inside a merged component joins its region, and one between two persons becomes a
   boundary, which the display shows.
6. **Detections**: per region the height-weighted centroid and the peak height:
   `cx = sum(h * row) / sum(h)`, `cy = sum(h * col) / sum(h)`. At most 8 detections per frame
   (one per track slot), in order of their component root; further regions are dropped.

The saddle heights are kept in a list of (component, component, height), at most 64 entries;
random noise frames need fewer than 32, and an overflow (counted, `Tracker_PairOverflows()`) only
drops a possible merge.

## 6. Track matching and lifecycle

- All (detection, track) pairs closer than 3 zones (squared distance under 9) are sorted by
  distance and assigned greedily from the closest; each detection and track at most once. At
  15 Hz, someone 1.7 m tall in a 2.5 m room moves about 1.2 zones per frame at 1.5 m/s and 2.4 zones
  at 3 m/s, within 3 zones, so no prediction is needed.
- A matched track takes the centroid, its half (Section 7), and the larger peak height.
- An unmatched track keeps its position and counts lost frames. After more than 3
  (`COAST_MAX`, 200 ms) it is deleted: long enough to bridge a few bad frames, short enough not
  to keep ghost tracks.
- An unmatched detection starts a track in the first free slot (8 slots); without a free slot
  it is not tracked.

## 7. Passages

Each track keeps the half it started in and its latest half. It starts in the half of its first
position (Section 3), and changes it only beyond a margin of 1 zone to either side of the midline
(`MARGIN_Y`): to the inner half from 4.5, to the outer half from 2.5. Between them it stays in its
half, so jitter on the midline changes nothing.

When the track is deleted and the halves differ, it is a passage: ending in the inner half is
inward, in the outer half outward. Deciding at deletion handles reversals: someone who turns back
ends in the half they started in, so nothing is counted. The passage's height is the track's peak
height.

Two limits are accepted:

- A person standing on the midline whose track restarts there (another head merging, a few noisy
  frames) may be missed or counted falsely, as the new track starts in either half.
- A track lost for more than 3 frames while crossing the midline is not counted: it ends in the
  outer half, and the new one starts in the inner half, or the reverse. Lost before or after the
  midline, the person counts once. This should be rare: at a normal pace a person crosses the view
  in about 7 frames.

For each passage the firmware increments its counter (DESIGN.md Section 4.2), turns the LED off
for 0.5 s (DESIGN.md Section 4.5) and logs `Passage inward, height 1712 mm`.

## 8. Firmware specifics

- State and work areas (5.9 KB) are in SRAM2, through the CubeMX linker script's `RAM2_region`
  section. SRAM1 is 90 % used in a development build, the 4 KB stack reserve included, so new state
  goes to SRAM2 too. `Tracker_Init()` clears them, as start-up does not.
- At each start of ranging (also after a sensor reset) the tracks and the filter history are
  dropped without passages. The background stays; its moving averages and times restart, except the
  5 min of the obstacle rule.
- The tracker took 2.7 to 3.2 ms per frame, averaged over 10 s, and up to 3.3 ms, of the 67 ms
  between two frames (Release build, 48 MHz, one minute; not measured with several people in view).
  The STM32WLE5 has no FPU, so the float arithmetic runs in C library routines.

## 9. JSON lines

A development build (`-DDEVELOPMENT=ON`) writes one line per frame on the UART:

```
{"n":812,"h":[0,0,...],"r":[-1,-1,...],"tr":[{"s":0,"cx":35,"cy":52,"h":1712,"lost":0}],"c":[12,9,0],"st":431,"ob":0,"bl":0,"bg":[...]}
```

| Field | Content |
|---|---|
| n | Frame number since ranging started; a gap shows a lost line |
| h | 64 filtered heights above the background, mm; -1 for a zone without a valid reading in this frame, unless the filter still holds a height |
| r | 64 region labels: track slot; -1 below 500 mm, not reached by the watershed or without a track slot; -2 boundary |
| tr | Active tracks: slot, cx and cy in tenths of a zone, peak height mm, lost frames |
| c | The device's inward and outward counters (as in the uplinks; zero after start-up and each rejoin) and fault bits (DESIGN.md Section 4.4), including this frame's passages |
| st | Frames the image has been still, up to 900; then the background follows it (Section 4.1) |
| ob | Frames since the image was last clear, up to 4500, when the obstacle is reported; 0 while clear (Section 4.1) |
| bl | Blind zones in the last full 10 s, as reported (DESIGN.md Section 4.4) |
| bg | 64 background distances, mm, -1 without one; every 15th frame only |

Every 10 s a stats line reports the resource use of that window (`App/dev_stats.c`):

```
{"stats":{"frames":146,"ints":146,"read_us":[4804,4822],"track_us":[2682,2727],"log_us":[392,684],"work_pm":116,"stack":1240,"stack_free":7504,"dropped":0,"overflows":0,"v5_mv":4946,"vdda_mv":3302,"joined":1,"ul_s":45,"dl_s":300,"no_dl":3}}
```

| Field | Content |
|---|---|
| frames, ints | Frames read and TOF_INT interrupts; fewer frames means frames lost to a slow main loop |
| read_us, track_us, log_us | Average and maximum time per frame, us: I2C frame read, tracker, JSON frame line |
| work_pm | CPU time in these three, per mille; the rest of the main loop polls the LoRaWAN stack |
| stack | Deepest stack use since start-up, bytes (free RAM1 is filled with a pattern at start-up) |
| stack_free | RAM1 below that depth never reached, bytes |
| dropped | JSON lines the trace FIFO had no room for, since start-up |
| overflows | Saddle pairs dropped (Section 5), since start-up; expected to stay 0 |
| v5_mv, vdda_mv | +5V input and VDDA (+3V3), mV, measured when the line is sent; 0 on an ADC error |
| joined | 1 with a network session, 0 while joining |
| ul_s, dl_s | Seconds since the last uplink sent and the last downlink received; -1 for none (`dl_s` also while joining) |
| no_dl | Uplinks since the last downlink; the device rejoins at 96 (DESIGN.md Section 4.3) |

Lines average about 420 B in an empty view (6.3 KB/s of the UART's 11.5 KB/s) and 60 B more per
person, calculated from the format; the background is sent once per second to stay within it.
`tracker_display.py` shows them (README).
