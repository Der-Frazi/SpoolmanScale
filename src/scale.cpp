// ============================================================
//  SpoolmanScale – Scale / NAU7802
//  scale.cpp — scale state variables and helper functions
//  Version: v0.5.12-beta.2
// ============================================================
#include "scale.h"
#include <Preferences.h>
#include <Arduino.h>

extern Preferences prefs;

// ── Scale state ───────────────────────────────────────────────
bool          scale_ready       = false;
float         scale_weight_g    = 0.0f;
float         cal_factor        = CAL_FACTOR_DEFAULT;
int32_t       zero_offset       = 0;
float         bag_weight_g      = 50.0f;
bool          g_whole_gram      = false;
unsigned long last_scale_ms     = 0;
float         scale_filter_buf[SCALE_FILTER_SIZE] = {0};
int           scale_filter_idx  = 0;
bool          scale_filter_full = false;

// ── NVS save helpers ─────────────────────────────────────────

void saveCalFactor(float factor) {
  cal_factor = factor;
  prefs.begin("spoolscale", false);
  prefs.putFloat("cal_factor", factor);
  prefs.end();
  Serial.printf("cal_factor saved: %.4f\n", factor);
}

void saveBagWeight(float weight) {
  bag_weight_g = weight;
  prefs.begin("spoolscale", false);
  prefs.putFloat("bag_weight", weight);
  prefs.end();
  Serial.printf("bag_weight saved: %.1fg\n", weight);
}

void saveTareOffset(int32_t offset) {
  zero_offset = offset;
  prefs.begin("spoolscale", false);
  prefs.putInt("zero_offset", offset);
  prefs.end();
  Serial.printf("zero_offset saved: %d\n", offset);
}

// ── Display formatting ────────────────────────────────────────

void fmtG(char* buf, size_t len, float val) {
  if (val > -0.5f && val < 0.5f) val = 0.0f;  // prevent "-0 g"
  if (g_whole_gram) snprintf(buf, len, "%.0f g", val);
  else              snprintf(buf, len, "%.1f g", val);
}
