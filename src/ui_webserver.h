// ============================================================
//  SpoolmanScale – Web UI / OTA Server
//  ui_webserver.h — declarations for startOtaServer / stopOtaServer
//  Version: v0.5.12-beta.2
// ============================================================
#pragma once

#include <WebServer.h>
#include <lvgl.h>

// ── Webserver object & state ─────────────────────────────
extern WebServer ota_server;
extern bool      ota_server_running;
extern bool      ota_upload_active;
extern lv_obj_t *lbl_ota_status;

// ── Extern: globals from main.cpp needed by webserver ───────
extern bool         wifi_ok;
extern bool         sd_available;
extern bool         sd_verbose;
extern int          spool_list_limit;
extern int          location_list_limit;

// Drying Reminder
extern uint8_t      g_dry_mode;
extern int          g_dry_man_yellow;
extern int          g_dry_man_red;
extern float        g_dry_mult_sealed;
extern int          g_dry_mat_yellow[7];
extern int          g_dry_mat_red[7];
extern bool         g_dry_mat_sealed[7];
extern const char*  DRY_MAT_NAMES[];
extern const int    DRY_MAT_DEF_YELLOW[];
extern const int    DRY_MAT_DEF_RED[];
extern const int    DRY_MAT_COUNT;

// Preferences (for NVS writes in webserver)
#include <Preferences.h>
extern Preferences  prefs;

// ── Public functions ──────────────────────────────────────
void startOtaServer();
void stopOtaServer();
