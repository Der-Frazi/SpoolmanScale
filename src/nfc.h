// ============================================================
//  SpoolmanScale – NFC / Tag Handling
//  nfc.h — declarations for NFC state, structs, and functions
//  Version: v0.5.12-beta.4
// ============================================================
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <Adafruit_PN532.h>

// ── Tag type enum ─────────────────────────────────────────────
enum TagType { TAG_BAMBU, TAG_SPOOLSCALE, TAG_BLANK, TAG_UNKNOWN };

// ── Bambu tag data struct ─────────────────────────────────────
struct BambuTagData {
  uint8_t  uid[4];
  char     uid_str[24];
  uint8_t  keys[16][6];
  uint8_t  blocks[64][16];
  bool     block_ok[64];
  // Parsed NFC fields
  char     tray_uuid[36];
  char     material[16];
  char     color_hex[8];
  char     vendor[32];
  char     detailed_filament[64];
  int      temp_min;
  int      temp_max;
  float    spool_weight;
  char     production_date[12];
  char     short_uid[20];
  // Spoolman fields (filled after API query)
  bool     spoolman_found;
  int      spoolman_id;
  float    spoolman_remaining;
  float    spoolman_total;
  char     spoolman_last_dried[32];
};

// ── Global NFC state (defined in nfc.cpp) ────────────────────
extern Adafruit_PN532 nfc;
extern bool           nfc_ok;
extern BambuTagData   g_tag;
extern bool           g_tag_ready;
extern bool           g_tag_displayed;

// ── Extern: globals from main.cpp needed by NFC functions ─────
extern bool           sd_verbose;
extern void           logSD(const char* msg);
extern void           logSDf(const char* fmt, ...);

// ── Public functions ─────────────────────────────────────────
bool deriveKeys(const uint8_t *uid, uint8_t uid_len, uint8_t keys[16][6]);
bool readSector(int sector, uint8_t key[6], uint8_t uid[4], uint8_t blocks[4][16]);
void parseTagData(BambuTagData &tag);
void scanTag(uint8_t *uid, uint8_t uid_len);

bool ntagReadPage(uint8_t page, uint8_t *buf);
bool ntagWritePage(uint8_t page, uint8_t *data);
TagType detectNtagType(uint8_t *uid, uint8_t uidLen);

bool readSpoolScaleTag(int *out_spool_id, char *out_uuid, size_t uuid_len);
bool writeSpoolScaleTag(int spool_id, const char *uuid_hex);
void generateUUID(char *out, size_t len);

// ── Matching helpers (used by link flow in main.cpp) ──────────
bool extractBambuSubtype(const char* material, char* out_kw, size_t out_size);
bool isSupportMaterial(const char* material_filter);
bool isSupportSpoolmanMat(const char* mat);
bool containsIgnoreCase(const char* haystack, const char* needle);
int  colorDistance(const char* hex_a, const char* hex_b);
