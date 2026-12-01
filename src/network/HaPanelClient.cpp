#include "HaPanelClient.h"

#include <ArduinoJson.h>
#include <Logging.h>
#include <ObfuscationUtils.h>
#include <PersistableStore.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

#include "HttpDownloader.h"

namespace {

constexpr const char* kConfigPath = "/.crosspoint/ha_panel.json";
constexpr const char* kDefaultBaseUrl = "http://192.168.20.11:8123";
constexpr int kHttpTimeoutMs = 5000;
constexpr size_t kMaxTokenChars = 512;
constexpr size_t kMaxBodyChars = 2048;

constexpr const char* kDimmerId = "light.study_room_dimmer";
constexpr const char* kBlindsId = "cover.study_blinds";
constexpr const char* kEveningId = "input_boolean.evening_lights_automation";
constexpr const char* kWaterFlowId = "sensor.waterflowrate_water_flow";
constexpr const char* kWaterDailyId = "sensor.total_water_consumption_daily";

const char* entityId(const HaEntity entity) {
  switch (entity) {
    case HaEntity::Dimmer:
      return kDimmerId;
    case HaEntity::Blinds:
      return kBlindsId;
    case HaEntity::Evening:
      return kEveningId;
    case HaEntity::WaterFlow:
      return kWaterFlowId;
    case HaEntity::WaterDaily:
      return kWaterDailyId;
  }
  return nullptr;
}

struct ServiceSpec {
  const char* domain;
  const char* service;
  HaEntity entity;
  bool usesArgument;
};

bool serviceSpec(const HaService service, ServiceSpec& spec) {
  switch (service) {
    case HaService::LightTurnOn:
      spec = {"light", "turn_on", HaEntity::Dimmer, true};
      return true;
    case HaService::LightTurnOff:
      spec = {"light", "turn_off", HaEntity::Dimmer, false};
      return true;
    case HaService::CoverSetTilt:
      spec = {"cover", "set_cover_tilt_position", HaEntity::Blinds, true};
      return true;
    case HaService::CoverStopTilt:
      spec = {"cover", "stop_cover_tilt", HaEntity::Blinds, false};
      return true;
    case HaService::InputBooleanToggle:
      spec = {"input_boolean", "toggle", HaEntity::Evening, false};
      return true;
  }
  return false;
}

void clearState(HaState& state) {
  state.loaded = false;
  state.httpOk = false;
  state.httpStatus = 0;
  state.unavailable = false;
  state.on = false;
  state.percent = -1;
  state.text[0] = '\0';
  state.unit[0] = '\0';
}

bool validBaseUrl(const char* url) {
  if (url == nullptr || url[0] == '\0') return false;
  const bool http = strncmp(url, "http://", 7) == 0;
  const bool https = strncmp(url, "https://", 8) == 0;
  if (!http && !https) return false;
  if (strlen(url) >= sizeof(HaConfig::baseUrl)) return false;
  if (strstr(url, "@") != nullptr || strstr(url, " ") != nullptr || strstr(url, "?") != nullptr ||
      strstr(url, "#") != nullptr || strstr(url, "\\") != nullptr) {
    return false;
  }
  return true;
}

void copyBaseUrl(char* dest, const size_t destLen, const char* src) {
  snprintf(dest, destLen, "%s", src);
  size_t len = strlen(dest);
  while (len > 0 && dest[len - 1] == '/') dest[--len] = '\0';
}

// Returns true when the file named some other entity. The value is not logged:
// a token pasted into the wrong field must not reach the serial log.
bool rejectEntityOverride(JsonDocument& doc, const char* key, const char* allowed) {
  if (!doc[key].is<const char*>()) return false;
  const char* value = doc[key].as<const char*>();
  if (value[0] == '\0' || strcmp(value, allowed) == 0) return false;
  LOG_ERR("HA", "Rejected %s override; firmware allowlist is fixed", key);
  doc[key] = allowed;
  return true;
}

bool buildStateUrl(char* dest, const size_t destLen, const char* base, const char* id) {
  if (!validBaseUrl(base) || id == nullptr) return false;
  const int wrote = snprintf(dest, destLen, "%s/api/states/%s", base, id);
  return wrote > 0 && static_cast<size_t>(wrote) < destLen;
}

bool readBody(const char* url, const char* token, std::string& body, int& status) {
  body.clear();
  body.reserve(512);
  status = 0;
  HttpDownloader::FetchOptions options;
  options.bearer = token;
  options.accept = "application/json";
  options.timeoutMs = kHttpTimeoutMs;
  options.statusOut = &status;
  bool truncated = false;
  const bool ok = HttpDownloader::fetchUrl(
      url,
      [&body, &truncated](const uint8_t* data, const size_t len) {
        if (len > kMaxBodyChars - body.size()) {
          truncated = true;
          return false;
        }
        body.append(reinterpret_cast<const char*>(data), len);
        return true;
      },
      options);
  if (truncated) status = 0;
  return ok && !truncated;
}

bool parseState(const HaEntity entity, const std::string& body, HaState& out) {
  JsonDocument doc;
  if (deserializeJson(doc, body)) {
    out.httpOk = false;
    out.httpStatus = 0;
    return false;
  }
  const char* state = doc["state"] | "";
  snprintf(out.text, sizeof(out.text), "%s", state);
  if (strcmp(state, "unavailable") == 0 || strcmp(state, "unknown") == 0 || state[0] == '\0') {
    out.unavailable = true;
    return true;
  }
  out.on = strcmp(state, "on") == 0;
  JsonVariantConst attrs = doc["attributes"];
  snprintf(out.unit, sizeof(out.unit), "%s", attrs["unit_of_measurement"] | "");

  switch (entity) {
    case HaEntity::Dimmer: {
      if (!out.on) {
        out.percent = 0;
        break;
      }
      const int brightness = attrs["brightness"] | -1;
      if (brightness >= 0) {
        out.percent = (brightness * 100 + 127) / 255;
      } else {
        out.percent = attrs["brightness_pct"] | -1;
      }
      if (out.percent > 100) out.percent = 100;
      break;
    }
    case HaEntity::Blinds: {
      int tilt = attrs["current_tilt_position"] | -1;
      if (tilt < 0) tilt = attrs["current_position"] | -1;
      if (tilt > 100) tilt = 100;
      out.percent = tilt;
      break;
    }
    case HaEntity::Evening:
    case HaEntity::WaterFlow:
    case HaEntity::WaterDaily:
      out.percent = -1;
      break;
  }
  return true;
}

}  // namespace

void haLoadConfig(HaConfig& out) {
  memset(&out, 0, sizeof(out));
  copyBaseUrl(out.baseUrl, sizeof(out.baseUrl), kDefaultBaseUrl);
  out.status = HaConfigStatus::Ok;

  JsonDocument doc;
  if (!PersistableStoreBase::readDocFromFile(kConfigPath, doc)) return;

  bool rewrite = false;
  if (doc["base_url"].is<const char*>()) {
    const char* base = doc["base_url"].as<const char*>();
    if (base[0] != '\0' && !validBaseUrl(base)) {
      LOG_ERR("HA", "Rejected base_url in ha_panel.json");
      out.baseUrl[0] = '\0';
      out.status = HaConfigStatus::BadUrl;
    } else if (base[0] != '\0') {
      copyBaseUrl(out.baseUrl, sizeof(out.baseUrl), base);
    }
  }

  bool ok = false;
  bool tooLong = false;
  std::string token = obfuscation::deobfuscateFromBase64(doc["token_obf"] | "", kMaxTokenChars, &ok, &tooLong);
  if (tooLong) {
    LOG_ERR("HA", "Token in ha_panel.json is too long");
    token.clear();
  }
  const bool plainPresent = doc["token"].is<const char*>() && doc["token"].as<const char*>()[0] != '\0';
  if (!ok && !tooLong && plainPresent) {
    const char* plain = doc["token"].as<const char*>();
    if (strlen(plain) > kMaxTokenChars) {
      LOG_ERR("HA", "Token in ha_panel.json is too long");
    } else {
      token.assign(plain);
      rewrite = true;
    }
  } else if (ok && plainPresent) {
    rewrite = true;
  }
  if (!token.empty()) {
    snprintf(out.token, sizeof(out.token), "%s", token.c_str());
    out.hasToken = true;
  }

  rewrite = rejectEntityOverride(doc, "dimmer_entity", kDimmerId) || rewrite;
  rewrite = rejectEntityOverride(doc, "blinds_entity", kBlindsId) || rewrite;
  rewrite = rejectEntityOverride(doc, "evening_entity", kEveningId) || rewrite;
  rewrite = rejectEntityOverride(doc, "water_flow_entity", kWaterFlowId) || rewrite;
  rewrite = rejectEntityOverride(doc, "water_daily_entity", kWaterDailyId) || rewrite;

  if (!rewrite) return;

  if (out.status == HaConfigStatus::Ok) doc["base_url"] = out.baseUrl;
  if (out.hasToken) doc["token_obf"] = obfuscation::obfuscateToBase64(token).c_str();
  doc.remove("token");
  doc["dimmer_entity"] = kDimmerId;
  doc["blinds_entity"] = kBlindsId;
  doc["evening_entity"] = kEveningId;
  doc["water_flow_entity"] = kWaterFlowId;
  doc["water_daily_entity"] = kWaterDailyId;
  if (!PersistableStoreBase::writeDocToFile(kConfigPath, doc)) {
    LOG_ERR("HA", "Failed to rewrite ha_panel.json");
  } else if (plainPresent) {
    LOG_DBG("HA", "Rewrote ha_panel.json with obfuscated token");
  }
}

bool haGetState(const HaConfig& cfg, const HaEntity entity, HaState& out) {
  clearState(out);
  out.loaded = true;
  if (!cfg.hasToken || cfg.status != HaConfigStatus::Ok) return false;
  const char* id = entityId(entity);
  char url[192];
  if (id == nullptr || !buildStateUrl(url, sizeof(url), cfg.baseUrl, id)) {
    LOG_ERR("HA", "Refused state URL");
    return false;
  }
  std::string body;
  const bool ok = readBody(url, cfg.token, body, out.httpStatus);
  out.httpOk = ok;
  if (!ok) {
    LOG_ERR("HA", "State request failed: HTTP %d", out.httpStatus);
    return false;
  }
  if (!parseState(entity, body, out)) {
    out.httpOk = false;
    out.httpStatus = 0;
    LOG_ERR("HA", "State response was not JSON");
    return false;
  }
  return true;
}

bool haCallService(const HaConfig& cfg, const HaService service, const int argument, HaState& out) {
  clearState(out);
  out.loaded = true;
  if (!cfg.hasToken || cfg.status != HaConfigStatus::Ok) return false;
  ServiceSpec spec{};
  if (!serviceSpec(service, spec)) {
    LOG_ERR("HA", "Refused service");
    return false;
  }
  const char* id = entityId(spec.entity);
  if (id == nullptr) {
    LOG_ERR("HA", "Refused service entity");
    return false;
  }

  char url[192];
  const int wrote = snprintf(url, sizeof(url), "%s/api/services/%s/%s", cfg.baseUrl, spec.domain, spec.service);
  if (wrote <= 0 || static_cast<size_t>(wrote) >= sizeof(url) || !validBaseUrl(cfg.baseUrl)) {
    LOG_ERR("HA", "Refused service URL");
    return false;
  }

  char body[160];
  if (spec.usesArgument && argument >= 0) {
    const int clamped = argument > 100 ? 100 : argument;
    const char* argKey = spec.entity == HaEntity::Dimmer ? "brightness_pct" : "tilt_position";
    snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"%s\":%d}", id, argKey, clamped);
  } else {
    snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", id);
  }

  std::string response;
  int status = 0;
  if (!HttpDownloader::postJson(url, body, cfg.token, response, &status, kHttpTimeoutMs)) {
    LOG_ERR("HA", "Service call failed: HTTP %d", status);
    out.httpStatus = status;
    return false;
  }
  return haGetState(cfg, spec.entity, out);
}
