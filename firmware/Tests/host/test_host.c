// SPDX-License-Identifier: MPL-2.0
/**
 * Host tests for pure firmware functions. Run: Tests/host/run.sh
 */
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "crc.h"
#include "hex.h"
#include "nfc_tag.h"
#include "rak_record.h"
#include "test_check.h"
#include "tracker.h"

int failures;

void TestFwUpdate(void);  /* test_fw.c */
void TestNorRecord(void); /* test_nor_record.c */
void TestUplink(void);    /* test_uplink.c */

static void TestHex(void)
{
  const uint8_t data[] = { 0x00U, 0x1FU, 0xA5U, 0xFFU };
  char text[HEX_SIZE(sizeof(data))];

  CHECK(strcmp(Hex_Format(data, sizeof(data), text, sizeof(text)), "001FA5FF") == 0);
  /* Only whole bytes that fit, then the terminator */
  CHECK(strcmp(Hex_Format(data, sizeof(data), text, 6U), "001F") == 0);
  CHECK(strcmp(Hex_Format(data, 0U, text, sizeof(text)), "") == 0);
}

static void TestCrc32(void)
{
  /* CRC-32 check value of "123456789", as zlib.crc32 gives it */
  CHECK(Crc32_Update(0U, (const uint8_t *)"123456789", 9U) == 0xCBF43926UL);
  /* Continuing over pieces gives the same result */
  CHECK(Crc32_Update(Crc32_Update(0U, (const uint8_t *)"1234", 4U), (const uint8_t *)"56789", 5U)
        == 0xCBF43926UL);
}

static void TestRakRecord(const char *path)
{
  static const uint8_t expected[8] = { 0xAC, 0x1F, 0x09, 0xFF, 0xFE, 0x12, 0x34, 0x56 };
  uint8_t page[4096];
  uint8_t eui[8];
  FILE *file = fopen(path, "rb");
  size_t len;

  CHECK(file != NULL);
  if (file == NULL)
  {
    return;
  }
  len = fread(page, 1U, sizeof(page), file);
  fclose(file);

  /* The bring-up board's record, with made-up IDs */
  CHECK(RakRecord_GetDevEui(page, len, eui) && (memcmp(eui, expected, 8U) == 0));

  /* Rejected: copies differ, wrong magic, too short, all-ones (erased) */
  page[49 + 7] ^= 0x01U;
  CHECK(!RakRecord_GetDevEui(page, len, eui));
  page[49 + 7] ^= 0x01U;
  page[0] = 0x00U;
  CHECK(!RakRecord_GetDevEui(page, len, eui));
  page[0] = 0xDDU;
  CHECK(!RakRecord_GetDevEui(page, RAK_RECORD_SIZE - 1U, eui));
  memset(&page[49], 0xFF, 8U);
  memset(&page[65], 0xFF, 8U);
  CHECK(!RakRecord_GetDevEui(page, len, eui));
}

static void TestTr005(void)
{
  /* Checksum example from LoRa Alliance TR005 (and TS018) */
  static const char example[] =
    "LW:D0:1122334455667788:AABBCCDDEEFF0011:AABB1122:OAABBCCDDEEFF:SYYWWNNNNNN:PFOOBAR";
  static const uint8_t dev_eui[8] = { 0xAC, 0x1F, 0x09, 0xFF, 0xFE, 0x12, 0x34, 0x56 };
  char text[TR005_MAX_LEN];

  CHECK(Crc16Modbus((const uint8_t *)example, strlen(example)) == 0xAF2CU);
  /* The bring-up board's string */
  CHECK((Tr005_Format(dev_eui, text, sizeof(text)) == 54U) &&
        (strcmp(text, "LW:D0:0000000000000000:AC1F09FFFE123456:FFFF0001:CD46B") == 0));
  CHECK(Tr005_Format(dev_eui, text, 54U) == 0U); /* no room for the terminator */
}

/* A damaged tag whose last record ends early must not be read past its end: each copy has exactly
 * its length, so that the address sanitizer (run.sh) sees it */
static void TestDamagedNfcTag(void)
{
  static const uint8_t no_id_length[] = { 0xE1, 0x43, 0x40, 0x01, 0x03, 0x03, 0x19, 0x01, 0x00 };
  static const uint8_t no_status[] = { 0xE1, 0x43, 0x40, 0x01, 0x03, 0x04, 0x11, 0x01, 0x00, 'T' };
  static const struct { const uint8_t *tag; size_t len; } damaged[] = {
    { no_id_length, sizeof(no_id_length) }, { no_status, sizeof(no_status) },
  };
  size_t offset;

  for (size_t i = 0U; i < (sizeof(damaged) / sizeof(damaged[0])); i++)
  {
    uint8_t *tag = malloc(damaged[i].len);

    CHECK(tag != NULL);
    memcpy(tag, damaged[i].tag, damaged[i].len);
    CHECK(!NfcTag_FindRecord(tag, damaged[i].len, NFC_FIRMWARE_PREFIX, NFC_FIRMWARE_LEN, &offset));
    free(tag);
  }
}

static void TestNfcTag(void)
{
  static const uint8_t expected_one[] = {
    0xE1, 0x43, 0x40, 0x01,       /* CC: read-only, 512 bytes, Read Multiple Blocks */
    0x03, 0x0B,                   /* NDEF TLV, 11 bytes */
    0xD1, 0x01, 0x07, 'T',        /* Text record, MB and ME, short, payload 7 bytes */
    0x02, 'e', 'n', 'a', 'b', 'c', 'd', /* UTF-8, "en", text */
    0xFE,                         /* terminator */
  };
  static const uint8_t expected_two[] = {
    0xE1, 0x43, 0x40, 0x01,
    0x03, 0x13,                   /* NDEF TLV, 19 bytes */
    0x91, 0x01, 0x05, 'T', 0x02, 'e', 'n', 'a', 'b', /* MB */
    0x51, 0x01, 0x06, 'T', 0x02, 'e', 'n', 'c', 'd', 'e', /* ME */
    0xFE,
  };
  const char *one[] = { "abcd" };
  const char *two[] = { "ab", "cde" };
  char fw[NFC_RECORD_MAX_LEN + 1U];
  char bl[NFC_RECORD_MAX_LEN + 1U];
  char tr005[] = "LW:D0:0000000000000000:AC1F09FFFE123456:FFFF0001:CD46B";
  const char *three[] = { tr005, fw, bl };
  const uint8_t dev_eui[8] = { 0xAC, 0x1F, 0x09, 0xFF, 0xFE, 0x12, 0x34, 0x56 };
  uint8_t tag[NFC_TAG_MAX_LEN];
  uint8_t device_tag[NFC_TAG_MAX_LEN];
  size_t len;
  size_t offset = 0U;

  CHECK(NfcTag_Build(one, 1U, 512U, tag, sizeof(tag)) == sizeof(expected_one));
  CHECK(memcmp(tag, expected_one, sizeof(expected_one)) == 0);
  CHECK(NfcTag_Build(one, 1U, 512U, tag, sizeof(expected_one) - 1U) == 0U);
  CHECK(NfcTag_Build(two, 2U, 512U, tag, sizeof(tag)) == sizeof(expected_two));
  CHECK(memcmp(tag, expected_two, sizeof(expected_two)) == 0);

  /* The version records: fixed length, padded with spaces */
  CHECK(NfcTag_Record(NFC_FIRMWARE_PREFIX, "1.3.0-2-g1a2b3c4-dirty", NFC_FIRMWARE_LEN, fw));
  CHECK((strlen(fw) == NFC_FIRMWARE_LEN) &&
        (strncmp(fw, "Firmware 1.3.0-2-g1a2b3c4-dirty   ", 34U) == 0) && (fw[40] == ' '));
  CHECK(NfcTag_Record(NFC_FIRMWARE_PREFIX, "12345678901234567890123456789012", NFC_FIRMWARE_LEN,
                      fw)); /* the longest version, 32 characters */
  CHECK(!NfcTag_Record(NFC_FIRMWARE_PREFIX, "123456789012345678901234567890123", NFC_FIRMWARE_LEN,
                       fw));
  CHECK(NfcTag_Record(NFC_BOOTLOADER_PREFIX, NULL, NFC_BOOTLOADER_LEN, bl));
  CHECK((strlen(bl) == NFC_BOOTLOADER_LEN) && (strncmp(bl, "Bootloader  ", 12U) == 0));

  /* The three records fit, and each version record is found where its text is */
  CHECK(NfcTag_Record(NFC_FIRMWARE_PREFIX, "installing", NFC_FIRMWARE_LEN, fw));
  len = NfcTag_Build(three, 3U, 512U, tag, sizeof(tag));
  CHECK((len > 0U) && (len <= NFC_TAG_MAX_LEN));
  CHECK(NfcTag_BuildDevice(dev_eui, "installing", 512U, device_tag, sizeof(device_tag)) == len);
  CHECK(memcmp(device_tag, tag, len) == 0);
  CHECK(NfcTag_FindRecord(tag, len, NFC_FIRMWARE_PREFIX, NFC_FIRMWARE_LEN, &offset) &&
        (memcmp(&tag[offset], fw, NFC_FIRMWARE_LEN) == 0));
  CHECK(NfcTag_FindRecord(tag, len, NFC_BOOTLOADER_PREFIX, NFC_BOOTLOADER_LEN, &offset) &&
        (memcmp(&tag[offset], bl, NFC_BOOTLOADER_LEN) == 0) &&
        ((offset + NFC_BOOTLOADER_LEN + 1U) == len)); /* the last record, then the terminator */
  CHECK(!NfcTag_FindRecord(tag, len, NFC_FIRMWARE_PREFIX, NFC_FIRMWARE_LEN - 1U, &offset));
  CHECK(!NfcTag_FindRecord(tag, len, "Firm", NFC_FIRMWARE_LEN, &offset)); /* "Firm" + space */
  CHECK(!NfcTag_FindRecord(tag, len - 20U, NFC_BOOTLOADER_PREFIX, NFC_BOOTLOADER_LEN, &offset));

  /* The first boards' tags: only the TR005 record */
  one[0] = tr005;
  len = NfcTag_Build(one, 1U, 512U, tag, sizeof(tag));
  CHECK(!NfcTag_FindRecord(tag, len, NFC_FIRMWARE_PREFIX, NFC_FIRMWARE_LEN, &offset));
  memset(tag, 0, sizeof(tag)); /* a blank tag */
  CHECK(!NfcTag_FindRecord(tag, sizeof(tag), NFC_FIRMWARE_PREFIX, NFC_FIRMWARE_LEN, &offset));
}

#define FLOOR_MM 2500
#define PERSON_MM 1700

typedef struct
{
  float x, y;   /* zone-grid position: row, column */
  float vy;     /* zones per frame along the crossing axis */
  float turn_y; /* turns back on reaching this column; 0 for none */
} Walker_t;

/* Heights of one frame: floor, plus a head-and-shoulders bump per walker */
static void WalkerFrame(const Walker_t *w, uint32_t n, TofFrame_t *frame)
{
  for (uint32_t z = 0U; z < TOF_ZONES; z++)
  {
    float best = 0.0f;

    for (uint32_t i = 0U; i < n; i++)
    {
      float dx = (float)(z / 8U) - w[i].x;
      float dy = (float)(z % 8U) - w[i].y;
      float h = PERSON_MM * expf(-((dx * dx) + (dy * dy)) / 1.6f);

      best = (h > best) ? h : best;
    }
    frame->targets[z] = 1U;
    frame->status[z][0] = TOF_STATUS_VALID;
    frame->distance_mm[z][0] = (int16_t)(FLOOR_MM - ((best > 200.0f) ? best : 0.0f));
    if (best > 200.0f) /* the floor behind the person */
    {
      frame->targets[z] = 2U;
      frame->status[z][1] = TOF_STATUS_VALID;
      frame->distance_mm[z][1] = FLOOR_MM;
    }
  }
}

/* Runs empty frames, then the walkers until all have left, then empty frames; counts passages */
static void Walk(Walker_t *w, uint32_t n, uint32_t *inward, uint32_t *outward)
{
  TofFrame_t frame;
  TrackerEvent_t events[TRACKER_MAX_TRACKS];

  *inward = 0U;
  *outward = 0U;
  Tracker_Init();
  for (uint32_t f = 0U; f < 200U; f++)
  {
    bool any = false;
    uint32_t count;

    for (uint32_t i = 0U; (i < n) && (f >= 10U); i++)
    {
      if ((w[i].turn_y != 0.0f) && (((w[i].vy > 0.0f) && (w[i].y >= w[i].turn_y)) ||
                                    ((w[i].vy < 0.0f) && (w[i].y <= w[i].turn_y))))
      {
        w[i].vy = -w[i].vy;
        w[i].turn_y = 0.0f;
      }
      w[i].y += w[i].vy;
    }
    for (uint32_t i = 0U; i < n; i++)
    {
      any = any || ((w[i].y > -3.0f) && (w[i].y < 11.0f));
    }
    WalkerFrame(w, any ? n : 0U, &frame);
    count = Tracker_Process(&frame, events, TRACKER_MAX_TRACKS, NULL);
    for (uint32_t e = 0U; e < count; e++)
    {
      CHECK(events[e].height_mm > 1200U); /* the peak zone may miss the head centre */
      if (events[e].direction == TRACKER_INWARD)
      {
        (*inward)++;
      }
      else
      {
        (*outward)++;
      }
    }
  }
}

static void TestTracker(void)
{
  uint32_t in;
  uint32_t out;
  Walker_t one_in[] = {{3.5f, -2.5f, 0.3f, 0.0f}};
  Walker_t one_out[] = {{3.5f, 9.5f, -0.3f, 0.0f}};
  Walker_t back[] = {{3.5f, -2.5f, 0.3f, 2.5f}};
  Walker_t two_in[] = {{1.0f, -2.5f, 0.25f, 0.0f}, {6.5f, -2.5f, 0.35f, 0.0f}};

  /* The inner half is columns 4-7 (INWARD_AT_HIGH_COLUMNS) */
  Walk(one_in, 1U, &in, &out);
  CHECK((in == 1U) && (out == 0U));
  Walk(one_out, 1U, &in, &out);
  CHECK((in == 0U) && (out == 1U));
  Walk(back, 1U, &in, &out);
  CHECK((in == 0U) && (out == 0U));
  Walk(two_in, 2U, &in, &out);
  CHECK((in == 2U) && (out == 0U));
}

#define STILL_FRAMES 900U /* BG_STILL_FRAMES: learning closer after 1 min of a still scene */
#define BOX_MM       1000 /* a box in rows 0-2, columns 5-7, away from the walkers' row 6 */
#define BOX_ZONE     14U  /* row 1, column 6 */

static bool InBox(uint32_t z)
{
  return ((z / 8U) <= 2U) && ((z % 8U) >= 5U);
}

/* Runs frames of moving walkers (each shown while on or near the grid) and, with box, the box;
 * every spike_every frames zone 60 reads 300 mm closer for one frame. Returns the passages. */
static uint32_t Scene(Walker_t *w, uint32_t n, bool box, uint32_t frames, uint32_t spike_every)
{
  static uint32_t frame_no;
  TofFrame_t frame;
  TrackerEvent_t events[TRACKER_MAX_TRACKS];
  uint32_t passages = 0U;

  for (uint32_t f = 0U; f < frames; f++)
  {
    Walker_t shown[4];
    uint32_t n_shown = 0U;

    for (uint32_t i = 0U; i < n; i++)
    {
      w[i].y += w[i].vy;
      if ((w[i].y > -3.0f) && (w[i].y < 11.0f))
      {
        shown[n_shown++] = w[i];
      }
    }
    WalkerFrame(shown, n_shown, &frame);
    for (uint32_t z = 0U; (z < TOF_ZONES) && box; z++)
    {
      if (InBox(z) && (frame.distance_mm[z][0] > (FLOOR_MM - BOX_MM)))
      {
        frame.targets[z] = 1U; /* the box fills the zone */
        frame.distance_mm[z][0] = FLOOR_MM - BOX_MM;
      }
    }
    frame_no++;
    if ((spike_every != 0U) && ((frame_no % spike_every) == 0U))
    {
      frame.distance_mm[60][0] = (int16_t)(frame.distance_mm[60][0] - 300);
    }
    passages += Tracker_Process(&frame, events, TRACKER_MAX_TRACKS, NULL);
  }
  return passages;
}

static bool NoTracks(void)
{
  for (uint32_t t = 0U; t < TRACKER_MAX_TRACKS; t++)
  {
    if (Tracker_Track(t)->active)
    {
      return false;
    }
  }
  return true;
}

/* Background re-learning (TRACKER.md Section 4.1) */
static void TestRelearning(void)
{
  Walker_t past[] = {{6.0f, -2.5f, 0.3f, 0.0f}};
  uint32_t passages;

  /* A box placed in view is learnt after the still time, and forgotten within 1 s of its
   * removal while someone walks past */
  Tracker_Init();
  passages = Scene(NULL, 0U, false, 30U, 0U);
  passages += Scene(NULL, 0U, true, STILL_FRAMES - 10U, 0U);
  CHECK(Tracker_BackgroundMm(BOX_ZONE) == FLOOR_MM);
  CHECK(!NoTracks());
  passages += Scene(NULL, 0U, true, 20U, 0U);
  CHECK(Tracker_BackgroundMm(BOX_ZONE) == (FLOOR_MM - BOX_MM));
  passages += Scene(NULL, 0U, true, 10U, 0U);
  CHECK(NoTracks());
  passages += Scene(past, 1U, false, 16U, 0U);
  CHECK(Tracker_BackgroundMm(BOX_ZONE) == FLOOR_MM);
  passages += Scene(past, 1U, false, 50U, 0U);
  CHECK(passages == 1U); /* the passer-by only */

  /* Something in view at power-up is cleared within 1 s of its leaving */
  Tracker_Init();
  passages = Scene(NULL, 0U, true, 5U, 0U);
  CHECK(Tracker_BackgroundMm(BOX_ZONE) == (FLOOR_MM - BOX_MM));
  passages += Scene(NULL, 0U, false, 16U, 0U);
  CHECK(Tracker_BackgroundMm(BOX_ZONE) == FLOOR_MM);
  CHECK(passages == 0U);

  /* A person standing and swaying is never learnt */
  Tracker_Init();
  passages = Scene(NULL, 0U, false, 30U, 0U);
  for (uint32_t f = 0U; f < (3U * STILL_FRAMES); f++)
  {
    Walker_t standing = {3.5f + (0.1f * sinf((float)f * 0.09f)),
                         4.5f + (0.2f * sinf((float)f * 0.14f)), 0.0f, 0.0f};

    passages += Scene(&standing, 1U, false, 1U, 0U);
  }
  CHECK(Tracker_BackgroundMm(28U) > (FLOOR_MM - 100));
  CHECK(!NoTracks());
  CHECK(passages == 0U);

  /* A passer-by restarts the still period; one noisy frame does not */
  Tracker_Init();
  past[0].y = -2.5f;
  passages = Scene(NULL, 0U, false, 30U, 0U);
  passages += Scene(NULL, 0U, true, 500U, 0U);
  passages += Scene(past, 1U, true, 60U, 0U);
  passages += Scene(NULL, 0U, true, STILL_FRAMES - 100U, 0U);
  CHECK(Tracker_BackgroundMm(BOX_ZONE) == FLOOR_MM);
  passages += Scene(NULL, 0U, true, 200U, 0U);
  CHECK(Tracker_BackgroundMm(BOX_ZONE) == (FLOOR_MM - BOX_MM));
  CHECK(passages == 1U);
  Tracker_Init();
  Scene(NULL, 0U, false, 30U, 0U);
  Scene(NULL, 0U, true, STILL_FRAMES + 10U, 97U);
  CHECK(Tracker_BackgroundMm(BOX_ZONE) == (FLOOR_MM - BOX_MM));
}

int main(int argc, char **argv)
{
  TestCrc32();
  TestHex();
  TestTr005();
  TestNfcTag();
  TestDamagedNfcTag();
  TestTracker();
  TestRelearning();
  TestNorRecord();
  TestFwUpdate();
  TestUplink();
  TestRakRecord((argc > 1) ? argv[1] : "Tests/data/rak_08037000.bin");
  printf("%s\n", (failures == 0) ? "host tests PASS" : "host tests FAIL");
  return (failures == 0) ? 0 : 1;
}
