// ============================================================
//  SpoolmanScale – Scale / NAU7802
//  scale.h — declarations for scale state and helper functions
//  Version: v0.5.12-beta.3
// ============================================================
#pragma once

#include <stdint.h>
#include <stddef.h>

// ── Constants ────────────────────────────────────────────────
#define CAL_FACTOR_DEFAULT  1.0f
#define SCALE_FILTER_SIZE   8

// ── Scale state (defined in scale.cpp) ───────────────────────
extern bool          scale_ready;
extern float         scale_weight_g;
extern float         cal_factor;
extern int32_t       zero_offset;
extern float         bag_weight_g;
extern bool          g_whole_gram;
extern unsigned long last_scale_ms;
extern float         scale_filter_buf[SCALE_FILTER_SIZE];
extern int           scale_filter_idx;
extern bool          scale_filter_full;

// ── Public functions ─────────────────────────────────────────
void saveCalFactor(float factor);
void saveBagWeight(float weight);
void saveTareOffset(int32_t offset);
void fmtG(char* buf, size_t len, float val);
