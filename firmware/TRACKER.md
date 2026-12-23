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
| Outputs | target count, distance, status | the only ones the tracker reads; 520 instead of 2092 bytes per frame over I2C (CMake sets the `VL53L8CX_DISABLE_*` options). Sigma, ambient and signal were tried and are too noisy to use |

A target is valid with status 5 or 9.

## 3. Coordinates and orientation

Zone `z` has row `z / 8` (X, along the doorway) and column `z % 8` (Y, the crossing axis).
Columns 0-3 are the outer half, 4-7 the inner half; a track is in the inner half when
`cy >= 4.0`. `INWARD_AT_HIGH_COLUMNS` in `App/tracker.c` (and in `tracker_display.py`) is 1, which
matches the board; 0 swaps the halves.

## 4. Background and height map

### 4.1 Background

Per zone, the background is the distance to what stays below the sensor: the floor, or an object
left there. The reading `r` is the closest valid target, as in the height map (Section 4.2), so
an object filling only part of a zone is learnt too. A frame without a valid target leaves the
zone unchanged.

A zone takes its first reading as the background. A reading within 100 mm (`BG_STABLE_MM`) then
updates it as an exponential moving average, `bg += 0.05 * (r - bg)`: a time constant of 20
frames (1.3 s, 63 % of a step). A person, about 1700 mm above the floor, is far outside the band.

#### 4.1.1 Learning farther

Per zone and fast: a reading more than 100 mm farther than the background becomes a candidate,
and the background once the readings stay within +/- 40 mm of it (`BG_STEADY_MM`, above the
sensor's noise) for 1 s (`BG_FARTHER_FRAMES`, 15 frames). Any other reading drops the candidate,
and one more than 100 mm farther than the background becomes the new one.

People only make readings closer, so this is safe whatever moves elsewhere. This clears what was
in view at the first reading (the installer on a ladder at power-up) or a learnt object, once
gone.

#### 4.1.2 Learning closer

Closer readings are learnt for the whole scene at once and slowly, only while nothing in view
moves. The scene is still while every zone's reading stays within +/- 40 mm of its reading at the
start of the still period; zones without a valid target are left out. A zone outside that band
in two consecutive frames starts a new period from the current readings; a single noisy reading
does not. After 1 min (`BG_STILL_FRAMES`, 900 frames) every zone whose reading is outside the
100 mm band takes it as the background, and a new period begins.

People are never that still: even standing, they sway, and the zones at the edges of their head
and shoulders jump between them and the floor. So only an object left in view is learnt closer.
Until then it is a lasting detection that holds a track slot and may merge with passers-by, but
never counts, as it does not cross the midline. Once learnt, its detection disappears and its
track ends by the rules of Sections 6 and 7.

Learning the whole scene at once never leaves fragments of a partly learnt object. A zone that
keeps flickering, such as an object's edge between it and the floor or a second target that
comes and goes, keeps the scene from being still: nothing is learnt closer, and an object in
view stays a detection.

### 4.2 Height map

```
h = bg - distance
```

`distance` is the closest valid target: with a person in the zone, the top of the head. The
sensor is on the ceiling, so a closer return means a taller object: a 1.7 m tall person in a
2.5 m room is at about 800 mm, a height of about 1700 mm. An empty zone has `h` of about 0;
negative values are taken as 0.

### 4.3 Temporal min/max filter

Each zone is filtered over its current and previous raw height:

```
filtered = min(h[n], h[n-1])   if h[n] < 500 mm   (MIN_PERSON_HEIGHT)
         = max(h[n], h[n-1])   otherwise
```

- Below 500 mm (background): the minimum suppresses upward noise spikes that could look like a
  person.
- At or above 500 mm (person): the maximum suppresses downward dips that could make a detection
  flicker out.

Both inputs are raw readings, so values never accumulate: a high reading lasts at most one extra
frame.

## 5. Segmentation

Only zones with a filtered height of at least 500 mm (`MIN_PERSON_HEIGHT`) take part.

1. **Sort**: active zones by descending height (insertion sort).
2. **Union-Find, stopping at saddles**: activate zones highest first. For each, collect the
   distinct components of its active, non-saddle 8-neighbours:
   - none: a new component (an isolated peak);
   - one: join it (basin growth);
   - two or more: the zone is a saddle, joins none, and its height is recorded for each
     component pair not recorded yet.

   As the sweep descends, the first encounter of two basins is at their highest connection: the
   key col for the prominence in step 4. Saddle zones are excluded from later neighbour scans, so
   a lower encounter cannot overwrite it. Union by rank and path splitting give near-O(1)
   lookups.
3. **Components**: every active zone is resolved to its component root; size and peak height
   per component. Components under 4 zones (`MIN_COMPONENT_SIZE`) are noise speckles.
4. **Prominence merge**: for each recorded pair of valid components,
   `prominence = min(peak C, peak D) - saddle height`. Pairs under 150 mm (`MIN_PROMINENCE`)
   look like one bumpy ridge rather than two heads, i.e. one person split by sensor noise. They
   are merged in one batch of unions, then the statistics are rebuilt. The pairs hold the roots
   at saddle time, which later unions may have changed, so both are resolved first.
5. **Watershed**: zones of valid components seed their region. The other active zones (from
   small components, saddles, near component edges), highest first, take the region of their
   assigned neighbours: one region joins it, several make a boundary, none leaves it
   unassigned. Saddle zones enter unassigned; lying between two regions, they almost always
   become boundaries, which the display shows.
6. **Detections**: per region the height-weighted centroid and the peak height:
   `cx = sum(h * row) / sum(h)`, `cy = sum(h * col) / sum(h)`. At most 8 detections per frame
   (one per track slot), in order of their component root; further regions are dropped.

The saddle heights are kept in a list of (component, component, height), at most 64 entries;
random noise frames need fewer than 32, and an overflow (counted, `Tracker_PairOverflows()`) only
drops a possible merge.

## 6. Track matching and lifecycle

- All (detection, track) pairs closer than 3 zones (squared distance under 9) are sorted by
  distance and assigned greedily from the closest; each detection and track at most once. At
  15 Hz and walking speeds up to about 3 m/s a centroid moves at most 1.5 zones per frame, well
  within 3 zones, so no prediction is needed.
- A matched track takes the centroid, the half of its `cy`, and the larger peak height.
- An unmatched track keeps its position and counts lost frames. After more than 3
  (`COAST_MAX`, 200 ms) it is deleted: long enough to bridge a few bad frames, short enough not
  to keep ghost tracks.
- An unmatched detection starts a track in the first free slot (8 slots); without a free slot
  it is not tracked.

## 7. Passages

Each track keeps the half it started in and its latest half, both from the midline rule of
Section 3. When it is deleted and the halves differ, it is a passage: ending in the inner half
is inward, in the outer half outward. Deciding at deletion handles reversals: someone who turns
back ends in the half they started in, so nothing is counted. The passage's height is the
track's peak height.

There is no margin around the midline: a track that ends in the other half counts however little it
moved. In a doorframe a person can only leave inward or outward, and a track lost and restarted
mid-crossing still counts once. What remains is a person standing still on the midline whose track
restarts there (another head merging, a few noisy frames): with the position jittering between the
halves, both tracks can count, giving a false passage or a false pair. This is accepted; the remedy
would be to count only from below about column 3 to above about column 5.

For each passage the firmware increments its counter (DESIGN.md Section 4.2), turns the LED off
for 0.5 s (DESIGN.md Section 4.5) and logs `Passage inward, height 1712 mm`.

## 8. Firmware specifics

- State and work areas (4.2 KB) are in SRAM2, through the CubeMX linker script's `RAM2_region`
  section. SRAM1 is 90 % used in a development build, the 4 KB stack reserve included, so new state
  goes to SRAM2 too. `Tracker_Init()` clears them, as start-up does not.
- At each start of ranging (also after a sensor reset) the tracks and the filter history are
  dropped without passages; the background stays, and the re-learning counts restart.
- The tracker takes about 1.5 ms per frame, average and maximum alike (Release build, 48 MHz;
  the STM32WLE5 has no FPU, so the float arithmetic runs in C library routines).

## 9. JSON lines

A development build (`-DDEVELOPMENT=ON`) writes one line per frame on the UART:

```
{"n":812,"h":[0,0,...],"r":[-1,-1,...],"tr":[{"s":0,"cx":35,"cy":52,"h":1712,"lost":0}],"c":[12,9,0],"st":431,"bg":[...]}
```

| Field | Content |
|---|---|
| n | Frame number since ranging started; a gap shows a lost line |
| h | 64 filtered heights above the background, mm |
| r | 64 region labels: track slot; -1 below 500 mm, not reached by the watershed or without a track slot; -2 boundary |
| tr | Active tracks: slot, cx and cy in tenths of a zone, peak height mm, lost frames |
| c | The device's inward and outward counters (as in the uplinks; zero after start-up and each rejoin) and fault bits (DESIGN.md Section 4.4), including this frame's passages |
| st | Frames the scene has been still, towards learning closer at 900 (Section 4.1.2) |
| bg | 64 background distances, mm, -1 without one; every 15th frame only |

Every 10 s a stats line reports the resource use of that window (`App/dev_stats.c`):

```
{"stats":{"frames":146,"ints":146,"read_us":[4804,4822],"track_us":[1471,1518],"log_us":[392,684],"work_pm":99,"stack":1240,"stack_free":7504,"dropped":0,"overflows":0,"v5_mv":4946,"vdda_mv":3302,"joined":1,"ul_s":45,"dl_s":300,"no_dl":3}}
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

Lines average about 380 B (5.7 KB/s of the UART's 11.5 KB/s); the background is sent once per
second to stay within it. `tracker_display.py` shows them (README).
