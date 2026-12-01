#pragma once

#include <cstdint>

// Home Assistant panel client. The long-lived token can call any entity on the
// server, and Home Assistant has no per-entity permission, so the allowlist of
// entity ids and services lives here. Callers pass these enums; the client
// refuses to build any other URL.

enum class HaEntity : uint8_t { Dimmer, Blinds, Evening, WaterFlow, WaterDaily };

enum class HaService : uint8_t { LightTurnOn, LightTurnOff, CoverSetTilt, CoverStopTilt, InputBooleanToggle };

enum class HaConfigStatus : uint8_t { Ok, BadUrl };

struct HaConfig {
  // No trailing slash. Empty when status is BadUrl.
  char baseUrl[128];
  // Plaintext in memory only. Never log this.
  char token[513];
  HaConfigStatus status;
  bool hasToken;
};

struct HaState {
  bool loaded;
  bool httpOk;
  int httpStatus;
  bool unavailable;
  bool on;
  // Brightness or tilt, 0-100. -1 when this entity has no such number.
  int percent;
  char text[40];
  char unit[24];
};

// Reads /.crosspoint/ha_panel.json. A missing file uses the built-in base URL
// and an empty token. A plaintext "token" is rewritten as XOR-obfuscated
// "token_obf" (same device-key scheme as opds_tokens.json). Entity ids in the
// file that are not the firmware allowlist are ignored.
void haLoadConfig(HaConfig& out);

// GET /api/states/<allowlisted entity>. Timeout is 5s.
bool haGetState(const HaConfig& cfg, HaEntity entity, HaState& out);

// POST /api/services/<domain>/<service> for an allowlisted pair, then refresh
// that entity. `argument` is brightness_pct or tilt_position; -1 omits it
// (light toggle-on, stop, input_boolean toggle).
bool haCallService(const HaConfig& cfg, HaService service, int argument, HaState& out);
