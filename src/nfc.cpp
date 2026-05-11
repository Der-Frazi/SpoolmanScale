// ============================================================
//  SpoolmanScale – NFC / Tag Handling
//  nfc.cpp — NFC state, crypto/KDF, tag scan, NTAG helpers
//  Version: v0.5.12-beta.5
// ============================================================
#include "nfc.h"
#include "bambu_blacklist.h"
#include "mbedtls/md.h"
#include <Arduino.h>
#include <Wire.h>
#include <esp_random.h>

extern TwoWire I2C_EXT;

// ── Bambu crypto constants ────────────────────────────────────
static const uint8_t BAMBU_MASTER_KEY[16] = {
  0x9a, 0x75, 0x9c, 0xf2, 0xc4, 0xf7, 0xca, 0xff,
  0x22, 0x2c, 0xb9, 0x76, 0x9b, 0x41, 0xbc, 0x96
};
static const uint8_t BAMBU_KDF_CONTEXT[] = "RFID-B";  // incl. \0

// ── NFC global state ──────────────────────────────────────────
Adafruit_PN532 nfc(-1, 12, &I2C_EXT);
bool           nfc_ok       = false;
BambuTagData   g_tag        = {};
bool           g_tag_ready  = false;
bool           g_tag_displayed = false;

// ── Crypto / KDF ─────────────────────────────────────────────
static bool hmac_sha256(const uint8_t *key, size_t key_len,
                         const uint8_t *data, size_t data_len,
                         uint8_t *out) {
  const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  return mbedtls_md_hmac(info, key, key_len, data, data_len, out) == 0;
}

static bool hkdf_expand(const uint8_t *prk,  size_t prk_len,
                         const uint8_t *info, size_t info_len,
                         uint8_t *okm,        size_t okm_len) {
  uint8_t t[32] = {0};
  size_t  t_len = 0;
  size_t  done  = 0;
  uint8_t counter = 1;
  while (done < okm_len) {
    uint8_t input[256];
    size_t  input_len = 0;
    memcpy(input, t, t_len);                   input_len += t_len;
    memcpy(input + input_len, info, info_len); input_len += info_len;
    input[input_len++] = counter++;
    if (!hmac_sha256(prk, prk_len, input, input_len, t)) return false;
    t_len = 32;
    size_t copy = (okm_len - done < 32) ? (okm_len - done) : 32;
    memcpy(okm + done, t, copy);
    done += copy;
  }
  return true;
}

bool deriveKeys(const uint8_t *uid, uint8_t uid_len, uint8_t keys[16][6]) {
  // HKDF-Extract: PRK = HMAC-SHA256(salt=MASTER_KEY, IKM=uid)
  uint8_t prk[32];
  if (!hmac_sha256(BAMBU_MASTER_KEY, 16, uid, uid_len, prk)) {
    Serial.println("HKDF-Extract error");
    return false;
  }
  // HKDF-Expand with context "RFID-B\0"
  uint8_t okm[96];
  if (!hkdf_expand(prk, 32, BAMBU_KDF_CONTEXT, 7, okm, 96)) {
    Serial.println("HKDF-Expand error");
    return false;
  }
  for (int i = 0; i < 16; i++) {
    memcpy(keys[i], okm + i * 6, 6);
  }
  return true;
}

// ============================================================
//  MIFARE CLASSIC – authenticate and read sector
//  Key B is used for Bambu-encrypted sectors
// ============================================================
bool readSector(int sector, uint8_t key[6], uint8_t uid[4], uint8_t blocks[4][16]) {
  uint8_t trailer_block = sector * 4 + 3;

  // Authenticate with key B
  if (!nfc.mifareclassic_AuthenticateBlock(uid, 4, trailer_block,
        MIFARE_CMD_AUTH_B, key)) {
    // Fallback: try key A
    if (!nfc.mifareclassic_AuthenticateBlock(uid, 4, trailer_block,
          MIFARE_CMD_AUTH_A, key)) {
      return false;
    }
  }

  // Read 3 data blocks (block 3 = trailer, contains keys)
  bool ok = true;
  for (int b = 0; b < 3; b++) {
    int block_num = sector * 4 + b;
    if (!nfc.mifareclassic_ReadDataBlock(block_num, blocks[b])) {
      memset(blocks[b], 0, 16);
      ok = false;
    }
  }
  return ok;
}

// ============================================================
//  PARSE TAG DATA
//  Based on BambuLabRfid.md documentation
// ============================================================
void parseTagData(BambuTagData &tag) {
  // tray_uuid: block 9 (verified with Spoolman: 4E3C9740796645ACBC2732FDD6456A0D)
  if (tag.block_ok[9]) {
    char uuid[33] = "";
    for (int i = 0; i < 16; i++) {
      sprintf(uuid + i * 2, "%02X", tag.blocks[9][i]);
    }
    strncpy(tag.tray_uuid, uuid, 32);
    tag.tray_uuid[32] = '\0';
  }

  // Material: sector 2, block 8
  // Material: block 4 (long form, e.g. "PETG HF")
  if (tag.block_ok[4]) {
    memset(tag.material, 0, sizeof(tag.material));
    strncpy(tag.material, (char*)tag.blocks[4], 15);
    for (int i = 0; i < 15; i++) {
      if (tag.material[i] < 0x20 || tag.material[i] > 0x7E) {
        tag.material[i] = 0; break;
      }
    }
  }

  // Color: block 5, bytes 0-2 = R,G,B (verified: FF D0 0B = #FFD00B)
  if (tag.block_ok[5]) {
    sprintf(tag.color_hex, "#%02X%02X%02X",
      tag.blocks[5][0], tag.blocks[5][1], tag.blocks[5][2]);
  }

  // Temperatures: block 6, bytes 8-9 = max, 10-11 = min (little endian, directly in °C)
  if (tag.block_ok[6]) {
    int t1 = tag.blocks[6][8]  | (tag.blocks[6][9]  << 8);  // 0x0104 = 260°C
    int t2 = tag.blocks[6][10] | (tag.blocks[6][11] << 8);  // 0x00E6 = 230°C
    if (t1 > 100 && t1 < 400) tag.temp_max = t1;
    if (t2 > 100 && t2 < 400) tag.temp_min = t2;
  }

  // Vendor/Vendor: Block 16 (ASCII, z.B. "Bambu Lab")
  if (tag.block_ok[16]) {
    memset(tag.vendor, 0, sizeof(tag.vendor));
    for (int i = 0; i < 16 && tag.blocks[16][i] != 0; i++) {
      char c = tag.blocks[16][i];
      if (c >= 0x20 && c <= 0x7E) tag.vendor[i] = c;
      else { tag.vendor[i] = 0; break; }
    }
  }

  // Production date: block 12 as ASCII "2025_03_07_04_18"
  if (tag.block_ok[12]) {
    char raw[17] = "";
    memcpy(raw, tag.blocks[12], 16);
    raw[16] = 0;
    // Format: YYYY_MM_DD_HH_MM -> DD.MM.YYYY
    if (raw[4] == '_' && raw[7] == '_') {
      snprintf(tag.production_date, sizeof(tag.production_date),
        "%.2s.%.2s.%.4s", raw+8, raw+5, raw);
    }
  }
}

// ============================================================
//  FULL TAG SCAN
// ============================================================

// ── Full tag scan ─────────────────────────────────────────────
void scanTag(uint8_t *uid, uint8_t uid_len) {
  memset(&g_tag, 0, sizeof(g_tag));
  memcpy(g_tag.uid, uid, 4);
  sprintf(g_tag.uid_str, "%02X:%02X:%02X:%02X",
    uid[0], uid[1], uid[2], uid[3]);

  Serial.printf("\n=== Tag gefunden: %s ===\n", g_tag.uid_str);
  logSDf("NFC: Bambu tag found UID=%s", g_tag.uid_str);

  // Derive keys
  Serial.println("Deriving keys...");
  if (!deriveKeys(uid, uid_len, g_tag.keys)) {
    Serial.println("Key derivation failed!");
    return;
  }

  // Print keys (serial monitor)
  for (int i = 0; i < 16; i++) {
    Serial.printf("Key %2d: %02X%02X%02X%02X%02X%02X\n", i,
      g_tag.keys[i][0], g_tag.keys[i][1], g_tag.keys[i][2],
      g_tag.keys[i][3], g_tag.keys[i][4], g_tag.keys[i][5]);
  }
  if (sd_verbose) {
    for (int i = 0; i < 16; i++) {
      logSDf("[verbose] KDF key %2d: %02X%02X%02X%02X%02X%02X", i,
        g_tag.keys[i][0], g_tag.keys[i][1], g_tag.keys[i][2],
        g_tag.keys[i][3], g_tag.keys[i][4], g_tag.keys[i][5]);
    }
  }

  // Read all 16 sectors
  Serial.println("Reading sectors...");
  int success_count = 0;
  // Build a compact verbose summary string: "0:OK 1:OK 2:FAIL ..."
  char sector_summary[160] = "";
  for (int sector = 0; sector < 16; sector++) {
    uint8_t sec_blocks[4][16];
    bool ok = readSector(sector, g_tag.keys[sector], uid, sec_blocks);
    for (int b = 0; b < 3; b++) {
      int block_num = sector * 4 + b;
      if (ok) {
        memcpy(g_tag.blocks[block_num], sec_blocks[b], 16);
        g_tag.block_ok[block_num] = true;
        success_count++;
      }
    }
    Serial.printf("Sector %2d: %s\n", sector, ok ? "OK" : "FAIL");
    if (sd_verbose) {
      char tmp[12];
      snprintf(tmp, sizeof(tmp), "%d:%s ", sector, ok ? "OK" : "FAIL");
      strncat(sector_summary, tmp, sizeof(sector_summary) - strlen(sector_summary) - 1);
    }
  }
  if (sd_verbose) logSDf("[verbose] sectors: %s", sector_summary);

  Serial.printf("%d/48 blocks read\n", success_count);
  logSDf("NFC: %d/48 blocks read", success_count);

  // Sector 0, block 0 is always readable (manufacturer data)
  uint8_t block0[16];
  if (nfc.mifareclassic_ReadDataBlock(0, block0)) {
    memcpy(g_tag.blocks[0], block0, 16);
    g_tag.block_ok[0] = true;
  }

  // Parse data
  parseTagData(g_tag);

  Serial.printf("tray_uuid: %s\n", g_tag.tray_uuid);
  Serial.printf("Material:  %s\n", g_tag.material);
  Serial.printf("Color:     %s\n", g_tag.color_hex);
  Serial.printf("Temp:      %d - %d C\n", g_tag.temp_min, g_tag.temp_max);
  Serial.printf("Vendor:    %s\n", g_tag.vendor);
  Serial.printf("Date:      %s\n", g_tag.production_date);

  g_tag_ready = true;
}


// ── NTAG helpers + matching helpers ──────────────────────────

bool ntagReadPage(uint8_t page, uint8_t *buf) {
  return nfc.ntag2xx_ReadPage(page, buf);
}

// ============================================================
//  WRITE NTAG (4 bytes per page)
// ============================================================
bool ntagWritePage(uint8_t page, uint8_t *data) {
  return nfc.ntag2xx_WritePage(page, data);
}

// ============================================================
//  TAG TYPE DETECTION
//  Reads page 4 of the NTAG and determines the type
// ============================================================
TagType detectNtagType(uint8_t *uid, uint8_t uidLen) {
  if (uidLen == 4) return TAG_BAMBU;
  if (uidLen != 7) return TAG_UNKNOWN;
  // This function is only used internally when page4 has already been read
  // In the NFC loop, page4 is read directly after readPassiveTargetID
  uint8_t page4[4] = {0};
  if (!nfc.ntag2xx_ReadPage(4, page4)) return TAG_UNKNOWN;
  if (memcmp(page4, "SPSC", 4) == 0) return TAG_SPOOLSCALE;
  if (page4[0] == 0x00 && page4[1] == 0x00 && page4[2] == 0x00 && page4[3] == 0x00) return TAG_BLANK;
  if (page4[0] == 0xFF && page4[1] == 0xFF && page4[2] == 0xFF && page4[3] == 0xFF) return TAG_BLANK;
  return TAG_UNKNOWN;
}

// ============================================================
//  READ SPOOLSCALE TAG (SPSC format)
//  Page 9:  "SPSC" magic
//  Page 10: spool_id (uint32 LE)
//  Page 11-14: UUID (16 bytes)
// ============================================================
bool readSpoolScaleTag(int *out_spool_id, char *out_uuid, size_t uuid_len) {
  uint8_t p10[4], p11[4], p12[4], p13[4], p14[4];
  if (!ntagReadPage(10, p10)) return false;
  if (!ntagReadPage(11, p11)) return false;
  if (!ntagReadPage(12, p12)) return false;
  if (!ntagReadPage(13, p13)) return false;
  if (!ntagReadPage(14, p14)) return false;

  *out_spool_id = p10[0] | (p10[1] << 8) | (p10[2] << 16) | (p10[3] << 24);

  snprintf(out_uuid, uuid_len, "%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x",
    p11[0], p11[1], p11[2], p11[3],
    p12[0], p12[1], p12[2], p12[3],
    p13[0], p13[1], p13[2], p13[3],
    p14[0], p14[1], p14[2], p14[3]);
  return true;
}

// ============================================================
//  WRITE SPOOLSCALE TAG
//  Page 9:  magic "SPSC" (after NDEF area pages 4-8)
//  Page 10: spool_id uint32 LE
//  Page 11-14: UUID (16 bytes)
// ============================================================
bool writeSpoolScaleTag(int spool_id, const char *uuid_hex) {
  uint8_t magic[4] = {'S','P','S','C'};
  if (!ntagWritePage(9, magic)) return false;

  uint8_t id_bytes[4];
  id_bytes[0] = spool_id & 0xFF;
  id_bytes[1] = (spool_id >> 8) & 0xFF;
  id_bytes[2] = (spool_id >> 16) & 0xFF;
  id_bytes[3] = (spool_id >> 24) & 0xFF;
  if (!ntagWritePage(10, id_bytes)) return false;

  uint8_t uuid_bytes[16];
  for (int i = 0; i < 16; i++) {
    unsigned int b;
    sscanf(uuid_hex + i * 2, "%02x", &b);
    uuid_bytes[i] = (uint8_t)b;
  }
  for (int p = 0; p < 4; p++) {
    if (!ntagWritePage(11 + p, uuid_bytes + p * 4)) return false;
  }
  return true;
}

// ============================================================
//  GENERATE UUID (ESP32 hardware random)
// ============================================================
void generateUUID(char *out, size_t len) {
  uint32_t a = esp_random();
  uint32_t b = esp_random();
  uint32_t c = esp_random();
  uint32_t d = esp_random();
  snprintf(out, len, "%08x%08x%08x%08x", a, b, c, d);
}

// ============================================================
//  HELPER: Extract Bambu subtype keyword from material string
//  e.g. "PLA-CF" -> "CF", "PETG-HF" -> "HF", "PLA Matte" -> "Matte"
//  Returns true if a subtype keyword was found and stored in out_kw.
// ============================================================
// Returns true if material has a known technical subtype (from BAMBU_PLA_SUBTYPE_BLACKLIST)
// and stores it in out_kw. "Basic", "Support for ..." etc. return false -> no subtype filter.
bool extractBambuSubtype(const char* material, char* out_kw, size_t out_size) {
  if (!material || !material[0]) return false;
  const char *sep = nullptr;
  for (const char *p = material; *p; p++) {
    if (*p == '-' || *p == ' ') { sep = p + 1; break; }
  }
  if (!sep || !*sep) return false;
  strncpy(out_kw, sep, out_size - 1);
  out_kw[out_size - 1] = '\0';
  int len = strlen(out_kw);
  while (len > 0 && out_kw[len-1] == ' ') out_kw[--len] = '\0';
  if (len == 0) return false;
  // Only filter by subtype if it is a known technical subtype (see bambu_blacklist.h)
  for (int i = 0; BAMBU_PLA_SUBTYPE_BLACKLIST[i]; i++) {
    if (strcasecmp(out_kw, BAMBU_PLA_SUBTYPE_BLACKLIST[i]) == 0) return true;
  }
  return false;
}

// Returns true if material_filter starts with "Support" (case-insensitive).
// In that case, matching is done against Spoolman materials ending in "-S".
bool isSupportMaterial(const char* material_filter) {
  return material_filter && strncasecmp(material_filter, "Support", 7) == 0;
}

// Returns true if the Spoolman material string is a support filament ("-S" suffix).
bool isSupportSpoolmanMat(const char* mat) {
  if (!mat) return false;
  size_t len = strlen(mat);
  return len >= 2 && mat[len-2] == '-' && (mat[len-1] == 'S' || mat[len-1] == 's');
}

// Case-insensitive substring search (like strcasestr, not always available on ESP32)
bool containsIgnoreCase(const char* haystack, const char* needle) {
  if (!haystack || !needle || !needle[0]) return false;
  size_t nlen = strlen(needle);
  size_t hlen = strlen(haystack);
  if (nlen > hlen) return false;
  for (size_t i = 0; i <= hlen - nlen; i++) {
    if (strncasecmp(haystack + i, needle, nlen) == 0) return true;
  }
  return false;
}

// Returns sum of absolute RGB differences between two "#RRGGBB" strings.
// Returns 999 if either string is invalid.
int colorDistance(const char* hex_a, const char* hex_b) {
  if (!hex_a || strlen(hex_a) < 7 || hex_a[0] != '#') return 999;
  if (!hex_b || strlen(hex_b) < 7 || hex_b[0] != '#') return 999;
  unsigned int r1,g1,b1, r2,g2,b2;
  if (sscanf(hex_a+1, "%02X%02X%02X", &r1, &g1, &b1) != 3) return 999;
  if (sscanf(hex_b+1, "%02X%02X%02X", &r2, &g2, &b2) != 3) return 999;
  return (int)(abs((int)r1-(int)r2) + abs((int)g1-(int)g2) + abs((int)b1-(int)b2));
}

