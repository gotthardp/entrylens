// SPDX-License-Identifier: MPL-2.0
/**
 * Person tracking pipeline; see TRACKER.md, which names each stage used below. The saddle
 * heights are kept in a pair list, and all state lives in SRAM2.
 *
 * Zone z of the 8x8 frame has row z / 8 (X, along the doorway) and column z % 8 (Y, the
 * crossing axis).
 */
#include "tracker.h"

#include <math.h>
#include <string.h>

/* Configuration parameters (TRACKER.md) */
#define BG_AVERAGE         15U        /* readings in a zone's moving average: 1 s */
#define BG_NOISE_MM        75         /* noise interval, to either side of its mid-point [mm] */
#define BG_FARTHER_FRAMES  BG_AVERAGE /* farther readings before they are the background: 1 s */
#define BG_STILL_FRAMES    900U       /* image still before the background follows it: 1 min */
#define BG_CLEAR_FRAMES    30U        /* zones at their background before the image is clear: 2 s */
#define BG_OBSTACLE_FRAMES 4500U      /* image not clear before an obstacle is reported: 5 min */
#define MIN_PERSON_HEIGHT  500.0f       /* filtering threshold [mm] */
#define MIN_PROMINENCE     150.0f       /* minimum size of a human head [mm] */
#define MIN_COMPONENT_SIZE 4U           /* zones of one person, at least */
#define MAX_MATCH_DIST_SQ  (3.0f * 3.0f)
#define COAST_MAX          3U

/* Orientation (TRACKER.md): the inner half is columns 4-7 when 1, columns 0-3 when 0. Set from a
 * doorway test. */
#define INWARD_AT_HIGH_COLUMNS 1
#define GRID_SIZE              8U
#define MID_Y                  ((GRID_SIZE - 1U) / 2.0f) /* zone centres are 0 to 7 */
#define MARGIN_Y               1.0f /* to either side of MID_Y: a track there keeps its half */

#define MAX_PAIRS 64U /* distinct saddle pairs per frame; random noise frames need < 32 */
#define NO_ROOT   0xFFU

typedef struct
{
  float cx, cy;      /* height-weighted centroid in zone-grid coordinates */
  float peak_height; /* maximum zone height in this region (mm) */
} Detection_t;

typedef struct
{
  float d2; /* squared distance */
  uint8_t det, track;
} MatchPair_t;

typedef struct
{
  int8_t track_of[TRACKER_MAX_TRACKS]; /* track slot of a detection, -1 if none */
  int8_t det_of[TRACKER_MAX_TRACKS];   /* detection of a track slot, -1 if none */
} Matches_t;

typedef struct
{
  uint8_t c, d; /* component roots at saddle detection, c < d */
  float height; /* saddle height: the highest connection of c and d */
} SaddlePair_t;

typedef struct
{
  /* Kept between frames */
  float background_mm[TOF_ZONES];
  bool bg_initialized[TOF_ZONES];
  bool bg_averaged[TOF_ZONES];    /* false while the background is still the first reading */
  int16_t recent_mm[TOF_ZONES][BG_AVERAGE]; /* the last readings, for the moving average */
  uint8_t recent_n[TOF_ZONES];    /* number of them */
  uint8_t recent_pos[TOF_ZONES];  /* where the next one goes */
  bool noise_out[TOF_ZONES];      /* the previous reading was outside the noise interval */
  bool bg_out[TOF_ZONES];         /* the previous reading was not the background */
  uint8_t far_frames[TOF_ZONES];  /* readings of the average in a row farther than the background */
  uint16_t still_frames;          /* frames the image has been still, up to BG_STILL_FRAMES */
  uint8_t clear_frames;           /* frames in a row with all zones at their background */
  uint16_t unclear_frames;        /* frames since the image was clear, up to BG_OBSTACLE_FRAMES */
  uint64_t blind_zones;           /* bit z: zone z had no valid reading in the last frame */
  float height_prev[TOF_ZONES]; /* previous frame's raw height, for the min/max filter */
  TrackerTrack_t tracks[TRACKER_MAX_TRACKS];
  uint32_t pair_overflows;

  /* Per-frame work areas */
  float height[TOF_ZONES];      /* raw height map */
  float height_filt[TOF_ZONES]; /* two-frame min/max filtered height map */
  uint8_t sorted_z[TOF_ZONES];  /* active zones by descending height */
  uint8_t uf_parent[TOF_ZONES];
  uint8_t uf_rank[TOF_ZONES];
  bool uf_active[TOF_ZONES];
  bool uf_saddle[TOF_ZONES];
  SaddlePair_t pairs[MAX_PAIRS];
  int8_t comp_of[TOF_ZONES];    /* component root per zone, -1 below the threshold */
  uint8_t comp_size[TOF_ZONES];
  float comp_max_h[TOF_ZONES];
  bool comp_valid[TOF_ZONES];   /* set for roots that pass the size filter */
  int8_t region_id[TOF_ZONES];
  float sum_h[TOF_ZONES];
  float sum_hr[TOF_ZONES];
  float sum_hc[TOF_ZONES];
  float peak_h[TOF_ZONES];
  int8_t root_to_det[TOF_ZONES];
} Tracker_t;

/* In SRAM2, through the CubeMX linker script's RAM2_region section.
 * Declared no-load like .bss: '@' starts a comment for the ARM assembler and drops the section
 * flags GCC appends. Otherwise the ELF gets a RAM segment, which OpenOCD's verify reports as
 * changed. SRAM2 is not cleared at start-up; Tracker_Init() clears it. */
#if defined(__arm__)
#define IN_SRAM2 __attribute__((section(".RAM2_region,\"aw\",%nobits@")))
#else
#define IN_SRAM2 /* host tests */
#endif

static Tracker_t tr IN_SRAM2;

static uint32_t Targets(const TofFrame_t *frame, uint32_t z)
{
  return (frame->targets[z] < TOF_TARGETS) ? frame->targets[z] : TOF_TARGETS;
}

/* Valid 8-connected neighbours of z */
static uint32_t Neighbours(uint32_t z, uint8_t nbrs[8])
{
  int32_t row = (int32_t)(z / GRID_SIZE);
  int32_t col = (int32_t)(z % GRID_SIZE);
  uint32_t n = 0U;

  for (int32_t dr = -1; dr <= 1; dr++)
  {
    for (int32_t dc = -1; dc <= 1; dc++)
    {
      int32_t r2 = row + dr;
      int32_t c2 = col + dc;

      if (((dr == 0) && (dc == 0)) || (r2 < 0) || (r2 >= (int32_t)GRID_SIZE) || (c2 < 0) ||
          (c2 >= (int32_t)GRID_SIZE))
      {
        continue;
      }
      nbrs[n++] = (uint8_t)((r2 * (int32_t)GRID_SIZE) + c2);
    }
  }
  return n;
}

/* Closest valid target of zone z in mm, or -1 without one */
static int16_t Reading(const TofFrame_t *frame, uint32_t z)
{
  int16_t closest = -1;

  for (uint32_t t = 0U; t < Targets(frame, z); t++)
  {
    if (Tof_TargetValid(frame->status[z][t]) &&
        ((closest < 0) || (frame->distance_mm[z][t] < closest)))
    {
      closest = frame->distance_mm[z][t];
    }
  }
  return closest;
}

static void AddReading(uint32_t z, int16_t r)
{
  tr.recent_mm[z][tr.recent_pos[z]] = r;
  tr.recent_pos[z] = (uint8_t)((tr.recent_pos[z] + 1U) % BG_AVERAGE);
  if (tr.recent_n[z] < BG_AVERAGE)
  {
    tr.recent_n[z]++;
  }
}

/* Moving average of zone z, the mid-point of its noise interval; it must have a reading */
static float MidPoint(uint32_t z)
{
  int32_t sum = 0;

  for (uint32_t i = 0U; i < tr.recent_n[z]; i++)
  {
    sum += tr.recent_mm[z][i];
  }
  return (float)sum / (float)tr.recent_n[z];
}

/* Background (TRACKER.md Section 4.1): the mid-points while the image has been still for 1 min or
 * longer, and of a zone that reads farther for 1 s */
static void UpdateBackground(const TofFrame_t *frame)
{
  bool any = false;
  bool still = true;
  bool clear = true;

  tr.blind_zones = 0U;
  for (uint32_t z = 0U; z < TOF_ZONES; z++)
  {
    int16_t r = Reading(frame, z);
    bool out;

    if (r < 0)
    {
      tr.blind_zones |= 1ULL << z;
      continue;
    }
    any = true;

    /* Calm zone: one reading outside the noise interval is stray, the second in a row counts */
    out = (tr.recent_n[z] > 0U) && (fabsf((float)r - MidPoint(z)) > (float)BG_NOISE_MM);
    still = still && !(out && tr.noise_out[z]);
    if (!out || tr.noise_out[z]) /* a stray one would shift the average, and the background */
    {
      AddReading(z, r);
      if (!tr.bg_initialized[z])
      {
        tr.background_mm[z] = r;
        tr.bg_initialized[z] = true;
      }
      if (!tr.bg_averaged[z] && (tr.recent_n[z] >= BG_AVERAGE))
      {
        tr.background_mm[z] = MidPoint(z);
        tr.bg_averaged[z] = true;
      }
      tr.far_frames[z] = (((float)r - tr.background_mm[z]) > (float)BG_NOISE_MM)
                             ? (uint8_t)(tr.far_frames[z] + 1U) : 0U;
    }
    tr.noise_out[z] = out;

    if (tr.far_frames[z] >= BG_FARTHER_FRAMES)
    {
      tr.background_mm[z] = MidPoint(z); /* of exactly these readings */
      tr.far_frames[z] = 0U;
    }
    out = fabsf((float)r - tr.background_mm[z]) > (float)BG_NOISE_MM;
    clear = clear && !(out && tr.bg_out[z]);
    tr.bg_out[z] = out;
  }
  if (!any)
  {
    return; /* such as the first frame after a start of ranging: says nothing about the image */
  }

  if (!still)
  {
    tr.still_frames = 0U;
  }
  else if (tr.still_frames < BG_STILL_FRAMES)
  {
    tr.still_frames++;
  }
  if (tr.still_frames >= BG_STILL_FRAMES)
  {
    for (uint32_t z = 0U; z < TOF_ZONES; z++)
    {
      if (tr.recent_n[z] > 0U)
      {
        tr.background_mm[z] = MidPoint(z);
        tr.far_frames[z] = 0U;
      }
    }
  }

  /* A flickering object is out of view for a frame now and then: that is not a clear image */
  if (!clear)
  {
    tr.clear_frames = 0U;
  }
  else if (tr.clear_frames < BG_CLEAR_FRAMES)
  {
    tr.clear_frames++;
  }
  if (tr.clear_frames >= BG_CLEAR_FRAMES)
  {
    tr.unclear_frames = 0U;
  }
  else if (tr.unclear_frames < BG_OBSTACLE_FRAMES)
  {
    tr.unclear_frames++;
  }
}

/* Height map: background minus the closest valid target */
static void ComputeHeightMap(const TofFrame_t *frame)
{
  for (uint32_t z = 0U; z < TOF_ZONES; z++)
  {
    tr.height[z] = 0.0f;
    if (!tr.bg_initialized[z])
    {
      continue;
    }
    for (uint32_t t = 0U; t < Targets(frame, z); t++)
    {
      float h;

      if (!Tof_TargetValid(frame->status[z][t]))
      {
        continue;
      }
      h = tr.background_mm[z] - frame->distance_mm[z][t];
      if (h > tr.height[z])
      {
        tr.height[z] = h;
      }
    }
  }
}

static uint8_t UfFind(uint8_t z)
{
  while (tr.uf_parent[z] != z)
  {
    tr.uf_parent[z] = tr.uf_parent[tr.uf_parent[z]]; /* path splitting */
    z = tr.uf_parent[z];
  }
  return z;
}

static void UfUnion(uint8_t a, uint8_t b)
{
  a = UfFind(a);
  b = UfFind(b);
  if (a == b)
  {
    return;
  }
  if (tr.uf_rank[a] < tr.uf_rank[b]) /* union by rank */
  {
    uint8_t t = a;
    a = b;
    b = t;
  }
  tr.uf_parent[b] = a;
  if (tr.uf_rank[a] == tr.uf_rank[b])
  {
    tr.uf_rank[a]++;
  }
}

/* Segmentation step 3, and again after the merges of step 4 */
static void RebuildStats(void)
{
  memset(tr.comp_size, 0, sizeof(tr.comp_size));
  memset(tr.comp_valid, 0, sizeof(tr.comp_valid));
  for (uint32_t z = 0U; z < TOF_ZONES; z++)
  {
    tr.comp_max_h[z] = 0.0f;
  }
  for (uint32_t z = 0U; z < TOF_ZONES; z++)
  {
    uint8_t root;

    if (tr.height_filt[z] < MIN_PERSON_HEIGHT)
    {
      tr.comp_of[z] = -1;
      continue;
    }
    root = UfFind((uint8_t)z);
    tr.comp_of[z] = (int8_t)root;
    tr.comp_size[root]++;
    if (tr.height_filt[z] > tr.comp_max_h[root])
    {
      tr.comp_max_h[root] = tr.height_filt[z];
    }
  }
  for (uint32_t z = 0U; z < TOF_ZONES; z++) /* set for root zones only */
  {
    if (tr.comp_of[z] == (int8_t)z)
    {
      tr.comp_valid[z] = (tr.comp_size[z] >= MIN_COMPONENT_SIZE);
    }
  }
}

/* Records the saddle height of the root pair at its first, i.e. highest, encounter */
static void RecordSaddle(uint8_t ra, uint8_t rb, float h, uint32_t *n_pairs)
{
  uint8_t c = (ra < rb) ? ra : rb;
  uint8_t d = (ra < rb) ? rb : ra;

  for (uint32_t i = 0U; i < *n_pairs; i++)
  {
    if ((tr.pairs[i].c == c) && (tr.pairs[i].d == d))
    {
      return;
    }
  }
  if (*n_pairs >= MAX_PAIRS)
  {
    tr.pair_overflows++;
    return;
  }
  tr.pairs[*n_pairs].c = c;
  tr.pairs[*n_pairs].d = d;
  tr.pairs[*n_pairs].height = h;
  (*n_pairs)++;
}

/* Segmentation step 1: insertion-sorts the active zones by descending height; returns their
 * number */
static uint32_t SortActiveZones(void)
{
  uint32_t n_active = 0U;

  for (uint32_t z = 0U; z < TOF_ZONES; z++)
  {
    float h = tr.height_filt[z];
    int32_t j = (int32_t)n_active - 1;

    if (h < MIN_PERSON_HEIGHT)
    {
      continue;
    }
    while ((j >= 0) && (tr.height_filt[tr.sorted_z[j]] < h))
    {
      tr.sorted_z[j + 1] = tr.sorted_z[j];
      j--;
    }
    tr.sorted_z[j + 1] = (uint8_t)z;
    n_active++;
  }
  return n_active;
}

/* Distinct roots of z's active, non-saddle neighbours */
static uint32_t NeighbourRoots(uint8_t z, uint8_t roots[8])
{
  uint8_t nbrs[8];
  uint32_t n_nbrs = Neighbours(z, nbrs);
  uint32_t n_roots = 0U;

  for (uint32_t n = 0U; n < n_nbrs; n++)
  {
    uint8_t q = nbrs[n];
    uint32_t k = 0U;
    uint8_t r;

    if (!tr.uf_active[q] || tr.uf_saddle[q])
    {
      continue;
    }
    r = UfFind(q);
    while ((k < n_roots) && (roots[k] != r))
    {
      k++;
    }
    if (k == n_roots)
    {
      roots[n_roots++] = r;
    }
  }
  return n_roots;
}

/* Segmentation step 2: activates the zones highest first and joins them into components; records
 * the saddles between these and returns their number */
static uint32_t JoinZones(uint32_t n_active)
{
  uint32_t n_pairs = 0U;

  for (uint32_t z = 0U; z < TOF_ZONES; z++)
  {
    tr.uf_parent[z] = (uint8_t)z;
    tr.uf_rank[z] = 0U;
    tr.uf_active[z] = false;
    tr.uf_saddle[z] = false;
  }
  for (uint32_t i = 0U; i < n_active; i++)
  {
    uint8_t z = tr.sorted_z[i];
    uint8_t roots[8];
    uint32_t n_roots = NeighbourRoots(z, roots);

    tr.uf_active[z] = true;
    if (n_roots == 1U) /* none: an isolated seed, its own root already */
    {
      UfUnion(z, roots[0]);
    }
    else if (n_roots >= 2U)
    {
      tr.uf_saddle[z] = true;
      for (uint32_t a = 0U; a < n_roots; a++)
      {
        for (uint32_t b = a + 1U; b < n_roots; b++)
        {
          RecordSaddle(roots[a], roots[b], tr.height_filt[z], &n_pairs);
        }
      }
    }
  }
  return n_pairs;
}

/* Segmentation step 4: merges the pairs of low prominence, from the highest saddle down, which is
 * the order they were recorded in. The pairs hold the roots at saddle time; later unions may have
 * changed them, so resolve both. */
static void MergeLowProminence(uint32_t n_pairs)
{
  for (uint32_t i = 0U; i < n_pairs; i++)
  {
    uint8_t rc = UfFind(tr.pairs[i].c);
    uint8_t rd = UfFind(tr.pairs[i].d);
    float lower_peak = fminf(tr.comp_max_h[rc], tr.comp_max_h[rd]);
    float higher_peak = fmaxf(tr.comp_max_h[rc], tr.comp_max_h[rd]);

    if ((rc == rd) || ((lower_peak - tr.pairs[i].height) >= MIN_PROMINENCE))
    {
      continue;
    }
    UfUnion(rc, rd);
    tr.comp_max_h[UfFind(rc)] = higher_peak; /* so a bump between two heads cannot join them */
  }
}

/* Segmentation steps 1-4; returns the number of active zones */
static uint32_t BuildComponents(void)
{
  uint32_t n_active = SortActiveZones();
  uint32_t n_pairs = JoinZones(n_active);

  RebuildStats(); /* step 3 */
  MergeLowProminence(n_pairs);
  RebuildStats();
  return n_active;
}

/* Segmentation step 5 */
static void Watershed(uint32_t n_active)
{
  for (uint32_t z = 0U; z < TOF_ZONES; z++)
  {
    int8_t root = tr.comp_of[z];

    tr.region_id[z] = ((root >= 0) && tr.comp_valid[root]) ? root : TRACKER_REGION_UNASSIGNED;
  }
  /* Descending sweep: unseeded zones take the region of their assigned neighbours */
  for (uint32_t i = 0U; i < n_active; i++)
  {
    uint8_t z = tr.sorted_z[i];
    uint8_t nbrs[8];
    uint32_t n_nbrs;
    int8_t seen = TRACKER_REGION_UNASSIGNED;
    bool conflict = false;

    if (tr.region_id[z] != TRACKER_REGION_UNASSIGNED)
    {
      continue;
    }
    n_nbrs = Neighbours(z, nbrs);
    for (uint32_t n = 0U; (n < n_nbrs) && !conflict; n++)
    {
      int8_t r = tr.region_id[nbrs[n]];

      if (r < 0)
      {
        continue;
      }
      if (seen == TRACKER_REGION_UNASSIGNED)
      {
        seen = r;
      }
      else if (seen != r)
      {
        conflict = true;
      }
    }
    if (conflict)
    {
      tr.region_id[z] = TRACKER_REGION_BOUNDARY;
    }
    else if (seen >= 0)
    {
      tr.region_id[z] = seen;
    }
  }
}

/* Segmentation step 6: one detection per valid region; region_id becomes detection indices */
static uint32_t ExtractDetections(Detection_t *dets, uint32_t max_dets)
{
  uint32_t n = 0U;

  memset(tr.sum_h, 0, sizeof(tr.sum_h));
  memset(tr.sum_hr, 0, sizeof(tr.sum_hr));
  memset(tr.sum_hc, 0, sizeof(tr.sum_hc));
  memset(tr.peak_h, 0, sizeof(tr.peak_h));
  for (uint32_t z = 0U; z < TOF_ZONES; z++)
  {
    int8_t r = tr.region_id[z];
    float h = tr.height_filt[z];

    if (r < 0)
    {
      continue;
    }
    tr.sum_h[r] += h;
    tr.sum_hr[r] += h * (float)(z / GRID_SIZE); /* row -> X -> cx */
    tr.sum_hc[r] += h * (float)(z % GRID_SIZE); /* col -> Y -> cy */
    if (h > tr.peak_h[r])
    {
      tr.peak_h[r] = h;
    }
  }
  for (uint32_t r = 0U; r < TOF_ZONES; r++)
  {
    tr.root_to_det[r] = -1;
  }
  for (uint32_t r = 0U; (r < TOF_ZONES) && (n < max_dets); r++)
  {
    if (!tr.comp_valid[r] || (tr.sum_h[r] <= 0.0f))
    {
      continue;
    }
    dets[n].cx = tr.sum_hr[r] / tr.sum_h[r];
    dets[n].cy = tr.sum_hc[r] / tr.sum_h[r];
    dets[n].peak_height = tr.peak_h[r];
    tr.root_to_det[r] = (int8_t)n++;
  }
  for (uint32_t z = 0U; z < TOF_ZONES; z++)
  {
    if (tr.region_id[z] >= 0)
    {
      tr.region_id[z] = tr.root_to_det[tr.region_id[z]];
    }
  }
  return n;
}

static bool InnerHalf(float cy)
{
#if INWARD_AT_HIGH_COLUMNS
  return cy >= MID_Y;
#else
  return cy < MID_Y;
#endif
}

/* Forgets the readings before a gap, and restarts the counts that need consecutive frames */
static void RestartLearning(void)
{
  memset(tr.recent_n, 0, sizeof(tr.recent_n));
  memset(tr.recent_pos, 0, sizeof(tr.recent_pos));
  memset(tr.noise_out, 0, sizeof(tr.noise_out));
  memset(tr.bg_out, 0, sizeof(tr.bg_out));
  memset(tr.far_frames, 0, sizeof(tr.far_frames));
  tr.still_frames = 0U;
  tr.clear_frames = 0U;
}

void Tracker_Init(void)
{
  memset(&tr, 0, sizeof(tr));
}

void Tracker_ClearTracks(void)
{
  memset(tr.tracks, 0, sizeof(tr.tracks));
  memset(tr.height_prev, 0, sizeof(tr.height_prev));
  RestartLearning();
}

/* Temporal min/max filter: the maximum above the threshold, the minimum below it */
static void FilterHeights(void)
{
  for (uint32_t z = 0U; z < TOF_ZONES; z++)
  {
    tr.height_filt[z] = (tr.height[z] < MIN_PERSON_HEIGHT) ? fminf(tr.height[z], tr.height_prev[z])
                                                           : fmaxf(tr.height[z], tr.height_prev[z]);
    tr.height_prev[z] = tr.height[z];
  }
}

/* The detection and track pairs within MAX_MATCH_DIST_SQ, by ascending distance */
static uint32_t MatchCandidates(const Detection_t *dets, uint32_t n_dets, MatchPair_t *pairs)
{
  uint32_t n = 0U;

  for (uint32_t d = 0U; d < n_dets; d++)
  {
    for (uint32_t t = 0U; t < TRACKER_MAX_TRACKS; t++)
    {
      float dr;
      float dc;
      float d2;
      uint32_t i;

      if (!tr.tracks[t].active)
      {
        continue;
      }
      dr = dets[d].cx - tr.tracks[t].cx;
      dc = dets[d].cy - tr.tracks[t].cy;
      d2 = (dr * dr) + (dc * dc);
      if (d2 >= MAX_MATCH_DIST_SQ)
      {
        continue;
      }
      /* Insertion sort: behind the pairs of the same distance */
      for (i = n; (i > 0U) && (pairs[i - 1U].d2 > d2); i--)
      {
        pairs[i] = pairs[i - 1U];
      }
      pairs[i].d2 = d2;
      pairs[i].det = (uint8_t)d;
      pairs[i].track = (uint8_t)t;
      n++;
    }
  }
  return n;
}

/* Greedy nearest neighbour: each detection and track matched at most once */
static void MatchTracks(const Detection_t *dets, uint32_t n_dets, Matches_t *m)
{
  MatchPair_t pairs[TRACKER_MAX_TRACKS * TRACKER_MAX_TRACKS];
  uint32_t n_pairs = MatchCandidates(dets, n_dets, pairs);

  for (uint32_t i = 0U; i < TRACKER_MAX_TRACKS; i++)
  {
    m->track_of[i] = -1;
    m->det_of[i] = -1;
  }
  for (uint32_t i = 0U; i < n_pairs; i++)
  {
    uint8_t d = pairs[i].det;
    uint8_t t = pairs[i].track;

    if ((m->track_of[d] == -1) && (m->det_of[t] == -1))
    {
      m->track_of[d] = (int8_t)t;
      m->det_of[t] = (int8_t)d;
    }
  }
}

/* Moves the matched tracks to their detections; counts lost frames of the others */
static void UpdateTracks(const Detection_t *dets, const Matches_t *m)
{
  for (uint32_t t = 0U; t < TRACKER_MAX_TRACKS; t++)
  {
    TrackerTrack_t *track = &tr.tracks[t];
    int8_t d = m->det_of[t];

    if (!track->active)
    {
      continue;
    }
    if (d >= 0)
    {
      track->cx = dets[d].cx;
      track->cy = dets[d].cy;
      track->lost = 0U;
      if (dets[d].peak_height > track->height_mm)
      {
        track->height_mm = dets[d].peak_height;
      }
      if (fabsf(track->cy - MID_Y) >= MARGIN_Y)
      {
        track->last_inner = InnerHalf(track->cy);
      }
    }
    else if (track->lost < UINT8_MAX)
    {
      track->lost++;
    }
  }
}

/* Deletes coasted tracks; a track that changed halves is a passage */
static uint32_t EndTracks(TrackerEvent_t *events, uint32_t max_events)
{
  uint32_t n = 0U;

  for (uint32_t t = 0U; t < TRACKER_MAX_TRACKS; t++)
  {
    TrackerTrack_t *track = &tr.tracks[t];

    if (!track->active || (track->lost <= COAST_MAX))
    {
      continue;
    }
    if ((n < max_events) && (track->first_inner != track->last_inner))
    {
      events[n].direction = track->last_inner ? TRACKER_INWARD : TRACKER_OUTWARD;
      events[n].height_mm = (uint16_t)track->height_mm;
      n++;
    }
    track->active = false;
  }
  return n;
}

/* New tracks from unmatched detections, while there are free slots */
static void StartTracks(const Detection_t *dets, uint32_t n_dets, Matches_t *m)
{
  uint32_t t = 0U;

  for (uint32_t d = 0U; d < n_dets; d++)
  {
    TrackerTrack_t *track;

    if (m->track_of[d] >= 0)
    {
      continue;
    }
    while ((t < TRACKER_MAX_TRACKS) && tr.tracks[t].active)
    {
      t++;
    }
    if (t == TRACKER_MAX_TRACKS)
    {
      return;
    }
    track = &tr.tracks[t];
    track->cx = dets[d].cx;
    track->cy = dets[d].cy;
    track->height_mm = dets[d].peak_height;
    track->first_inner = InnerHalf(dets[d].cy);
    track->last_inner = track->first_inner;
    track->lost = 0U;
    track->active = true;
    m->track_of[d] = (int8_t)t;
  }
}

uint32_t Tracker_Process(const TofFrame_t *frame, TrackerEvent_t *events, uint32_t max_events,
                         TrackerDiag_t *diag)
{
  Detection_t dets[TRACKER_MAX_TRACKS];
  Matches_t matches;
  uint32_t n_dets;
  uint32_t n;

  UpdateBackground(frame);
  ComputeHeightMap(frame);
  FilterHeights();
  Watershed(BuildComponents());
  n_dets = ExtractDetections(dets, TRACKER_MAX_TRACKS);

  MatchTracks(dets, n_dets, &matches);
  UpdateTracks(dets, &matches);
  n = EndTracks(events, max_events);
  StartTracks(dets, n_dets, &matches);

  if (diag != NULL)
  {
    for (uint32_t z = 0U; z < TOF_ZONES; z++)
    {
      int8_t r = tr.region_id[z];

      diag->height_mm[z] = (int16_t)tr.height_filt[z];
      if ((diag->height_mm[z] == 0) && (Reading(frame, z) < 0))
      {
        diag->height_mm[z] = TRACKER_HEIGHT_BLIND;
      }
      diag->region[z] = (r >= 0) ? matches.track_of[r] : r;
    }
  }
  return n;
}

int16_t Tracker_BackgroundMm(uint32_t zone)
{
  return tr.bg_initialized[zone] ? (int16_t)tr.background_mm[zone] : -1;
}

uint32_t Tracker_StillFrames(void)
{
  return tr.still_frames;
}

bool Tracker_Obstacle(void)
{
  return tr.unclear_frames >= BG_OBSTACLE_FRAMES;
}

uint32_t Tracker_ObstacleFrames(void)
{
  return tr.unclear_frames;
}

uint64_t Tracker_BlindZones(void)
{
  return tr.blind_zones;
}

const TrackerTrack_t *Tracker_Track(uint32_t slot)
{
  return &tr.tracks[slot];
}

uint32_t Tracker_PairOverflows(void)
{
  return tr.pair_overflows;
}
