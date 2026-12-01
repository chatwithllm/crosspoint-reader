#include "HaPanelActivity.h"

#include <I18n.h>
#include <TrustedTime.h>
#include <WiFi.h>

#include <algorithm>
#include <cstring>
#include <ctime>

#include "HapticFeedback.h"
#include "WifiCredentialStore.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {

constexpr unsigned long kWifiJoinMs = 12000;
constexpr unsigned long kNavRepeatMs = 220;
constexpr int kTitleBand = 26;
constexpr int kButtonRow = 56;

const char* stateLine(const HaState& state, char* buf, const size_t len) {
  if (!state.loaded) {
    snprintf(buf, len, "%s", tr(STR_LOADING));
    return buf;
  }
  if (!state.httpOk) {
    if (state.httpStatus > 0) {
      snprintf(buf, len, tr(STR_HA_HTTP), state.httpStatus);
    } else {
      snprintf(buf, len, "%s", tr(STR_HA_ERROR));
    }
    return buf;
  }
  if (state.unavailable) {
    snprintf(buf, len, "%s", tr(STR_HA_UNAVAILABLE));
    return buf;
  }
  return nullptr;
}

// A failed call clears the slot inside the client. Put the last good reading back
// so the next dimmer step does not restart from 0, and keep the failure visible.
bool keepGoodReading(HaState& slot, const HaState& previous, const bool ok) {
  if (ok) return true;
  // Also restore a snapshot that already records a failed refresh of a good level.
  if (previous.loaded) {
    const int status = slot.httpStatus;
    slot = previous;
    slot.loaded = true;
    slot.httpOk = false;
    slot.httpStatus = status;
  }
  return false;
}

}  // namespace

HaPanelActivity::HaPanelActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : Activity("HaPanel", renderer, mappedInput) {}

void HaPanelActivity::showConfigBanner() {
  if (config.status == HaConfigStatus::BadUrl) {
    setBanner(Banner::BadUrl);
  } else if (!config.hasToken) {
    setBanner(Banner::NoToken);
  } else if (phase == Phase::Connecting) {
    setBanner(Banner::Connecting);
  } else if (!wifiUp()) {
    setBanner(phase == Phase::Offline ? Banner::NoWifi : Banner::Offline);
  } else {
    setBanner(Banner::Working);
  }
}

void HaPanelActivity::onEnter() {
  Activity::onEnter();
  haLoadConfig(config);
  afterWifi = Command::FetchAll;
  if (wifiUp()) {
    phase = Phase::Ready;
  } else if (joinSavedWifi()) {
    phase = Phase::Connecting;
  } else {
    phase = Phase::Offline;
  }
  showConfigBanner();
  dirty = DirtyAll;
  requestUpdate();
}

void HaPanelActivity::onExit() {
  wifiOff();
  memset(config.token, 0, sizeof(config.token));
  config.hasToken = false;
  Activity::onExit();
}

void HaPanelActivity::wifiOff() {
  if (WiFi.getMode() == WIFI_MODE_NULL) return;
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

bool HaPanelActivity::wifiUp() const {
  return WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0);
}

bool HaPanelActivity::joinSavedWifi() {
  WIFI_STORE.loadFromFile();
  const std::string last = WIFI_STORE.getLastConnectedSsid();
  std::optional<WifiCredential> cred = last.empty() ? std::nullopt : WIFI_STORE.findCredential(last);
  if (!cred) cred = WIFI_STORE.getCredentialAt(0);
  if (!cred) return false;
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.begin(cred->ssid.c_str(), cred->password.c_str());
  wifiDeadline = millis() + kWifiJoinMs;
  return true;
}

bool HaPanelActivity::stopRequested() {
  mappedInput.update(true);
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
    return true;
  }
  if (mappedInput.wasHomeGesture()) {
    activityManager.goHome();
    return true;
  }
  return false;
}

void HaPanelActivity::setBanner(const Banner next) {
  banner = next;
  switch (next) {
    case Banner::Connecting:
      snprintf(bannerText, sizeof(bannerText), "%s", tr(STR_CONNECTING));
      break;
    case Banner::NoWifi:
      snprintf(bannerText, sizeof(bannerText), "%s", tr(STR_HA_NO_WIFI));
      break;
    case Banner::Offline:
      snprintf(bannerText, sizeof(bannerText), "%s", tr(STR_HA_OFFLINE));
      break;
    case Banner::NoToken:
      snprintf(bannerText, sizeof(bannerText), "%s", tr(STR_HA_NO_TOKEN));
      break;
    case Banner::BadUrl:
      snprintf(bannerText, sizeof(bannerText), "%s", tr(STR_HA_BAD_URL));
      break;
    case Banner::Working:
      snprintf(bannerText, sizeof(bannerText), "%s", tr(STR_HA_WORKING));
      break;
    case Banner::Updated:
      snprintf(bannerText, sizeof(bannerText), "%s %s", tr(STR_HA_UPDATED), clockText);
      break;
    case Banner::Error:
      snprintf(bannerText, sizeof(bannerText), "%s", tr(STR_HA_ERROR));
      break;
  }
}

void HaPanelActivity::noteClock() {
  time_t now = static_cast<time_t>(trustedtime::trustedNow());
  if (now <= 0) now = time(nullptr);
  tm local{};
  localtime_r(&now, &local);
  if (local.tm_year + 1900 < 2025) {
    snprintf(clockText, sizeof(clockText), "--:--");
  } else {
    snprintf(clockText, sizeof(clockText), "%02d:%02d", local.tm_hour, local.tm_min);
  }
}

HaPanelActivity::Box HaPanelActivity::insetBox(const Box box, const int dx, const int dy) {
  Box out{box.x + dx, box.y + dy, box.w - dx * 2, box.h - dy * 2};
  if (out.w < 1) out.w = 1;
  if (out.h < 1) out.h = 1;
  return out;
}

void HaPanelActivity::splitColumns(const Box area, Box& left, Box& mid, Box& right) {
  constexpr int gap = 4;
  const int col = std::max(1, (area.w - gap * 2) / 3);
  left = {area.x, area.y, col, area.h};
  mid = {area.x + col + gap, area.y, col, area.h};
  right = {mid.x + col + gap, area.y, area.x + area.w - (mid.x + col + gap), area.h};
  if (right.w < 1) right.w = 1;
}

void HaPanelActivity::markFocus(const Focus target) {
  switch (target) {
    case Focus::DimmerMinus:
    case Focus::DimmerCenter:
    case Focus::DimmerPlus:
      dirty |= DirtyDimmer;
      break;
    case Focus::BlindsOpen:
    case Focus::BlindsClose:
    case Focus::BlindsStop:
      dirty |= DirtyBlinds;
      break;
    case Focus::Evening:
      dirty |= DirtyEvening;
      break;
    case Focus::Refresh:
      dirty |= DirtyStatus;
      break;
    case Focus::Count:
      break;
  }
}

void HaPanelActivity::moveFocus(const int delta) {
  const int count = static_cast<int>(Focus::Count);
  int index = static_cast<int>(focus);
  markFocus(focus);
  index = (index + delta + count) % count;
  focus = static_cast<Focus>(index);
  markFocus(focus);
  lastNavMs = millis();
  requestUpdate();
}

void HaPanelActivity::activateFocused() { activate(focus); }

void HaPanelActivity::activate(const Focus target) {
  if (phase == Phase::Connecting) return;
  if (target != focus) {
    markFocus(focus);
    focus = target;
    markFocus(focus);
  }
  haLoadConfig(config);
  Command command = Command::None;
  switch (target) {
    case Focus::DimmerMinus:
      command = Command::DimmerDown;
      break;
    case Focus::DimmerCenter:
      command = Command::DimmerToggle;
      break;
    case Focus::DimmerPlus:
      command = Command::DimmerUp;
      break;
    case Focus::BlindsOpen:
      command = Command::BlindsOpen;
      break;
    case Focus::BlindsClose:
      command = Command::BlindsClose;
      break;
    case Focus::BlindsStop:
      command = Command::BlindsStop;
      break;
    case Focus::Evening:
      command = Command::EveningToggle;
      break;
    case Focus::Refresh:
      command = Command::FetchAll;
      break;
    case Focus::Count:
      return;
  }
  if (config.status == HaConfigStatus::BadUrl) {
    phase = Phase::Offline;
    setBanner(Banner::BadUrl);
    dirty = DirtyAll;
    requestUpdate();
    return;
  }
  if (!config.hasToken) {
    phase = Phase::Offline;
    setBanner(Banner::NoToken);
    dirty = DirtyAll;
    requestUpdate();
    return;
  }
  if (!wifiUp()) {
    afterWifi = command;
    if (!joinSavedWifi()) {
      phase = Phase::Offline;
      setBanner(Banner::NoWifi);
      dirty |= DirtyStatus;
      requestUpdate();
      return;
    }
    phase = Phase::Connecting;
    setBanner(Banner::Connecting);
    dirty |= DirtyStatus;
    requestUpdate();
    return;
  }
  run(command);
}

void HaPanelActivity::run(const Command command) {
  phase = Phase::Ready;
  setBanner(Banner::Working);
  dirty |= DirtyStatus;
  requestUpdateAndWait();
  if (stopRequested()) return;

  bool ok = false;
  switch (command) {
    case Command::None:
      return;
    case Command::FetchAll: {
      const HaState prevDimmer = dimmer;
      const HaState prevBlinds = blinds;
      const HaState prevEvening = evening;
      const HaState prevFlow = waterFlow;
      const HaState prevDaily = waterDaily;
      ok = keepGoodReading(dimmer, prevDimmer, haGetState(config, HaEntity::Dimmer, dimmer));
      if (stopRequested()) return;
      ok = keepGoodReading(blinds, prevBlinds, haGetState(config, HaEntity::Blinds, blinds)) && ok;
      if (stopRequested()) return;
      ok = keepGoodReading(evening, prevEvening, haGetState(config, HaEntity::Evening, evening)) && ok;
      if (stopRequested()) return;
      ok = keepGoodReading(waterFlow, prevFlow, haGetState(config, HaEntity::WaterFlow, waterFlow)) && ok;
      if (stopRequested()) return;
      ok = keepGoodReading(waterDaily, prevDaily, haGetState(config, HaEntity::WaterDaily, waterDaily)) && ok;
      dirty = DirtyAll;
      break;
    }
    case Command::DimmerDown:
    case Command::DimmerUp:
    case Command::DimmerToggle: {
      const HaState previous = dimmer;
      int current = dimmer.percent;
      if (current < 0) current = dimmer.on ? 100 : 0;
      if (command == Command::DimmerToggle) {
        ok = dimmer.on ? haCallService(config, HaService::LightTurnOff, -1, dimmer)
                       : haCallService(config, HaService::LightTurnOn, -1, dimmer);
      } else {
        const int delta = command == Command::DimmerUp ? 10 : -10;
        int next = current + delta;
        if (next < 0) next = 0;
        if (next > 100) next = 100;
        ok = next == 0 ? haCallService(config, HaService::LightTurnOff, -1, dimmer)
                       : haCallService(config, HaService::LightTurnOn, next, dimmer);
      }
      ok = keepGoodReading(dimmer, previous, ok);
      dirty |= DirtyDimmer | DirtyStatus;
      break;
    }
    case Command::BlindsOpen:
    case Command::BlindsClose:
    case Command::BlindsStop: {
      const HaState previous = blinds;
      if (command == Command::BlindsOpen) ok = haCallService(config, HaService::CoverSetTilt, 50, blinds);
      if (command == Command::BlindsClose) ok = haCallService(config, HaService::CoverSetTilt, 0, blinds);
      if (command == Command::BlindsStop) ok = haCallService(config, HaService::CoverStopTilt, -1, blinds);
      ok = keepGoodReading(blinds, previous, ok);
      dirty |= DirtyBlinds | DirtyStatus;
      break;
    }
    case Command::EveningToggle: {
      const HaState previous = evening;
      ok = keepGoodReading(evening, previous, haCallService(config, HaService::InputBooleanToggle, -1, evening));
      dirty |= DirtyEvening | DirtyStatus;
      break;
    }
  }
  if (stopRequested()) return;
  if (!wifiUp()) {
    phase = Phase::Offline;
    setBanner(Banner::Offline);
  } else if (ok) {
    noteClock();
    setBanner(Banner::Updated);
    phase = Phase::Ready;
  } else {
    setBanner(Banner::Error);
    phase = Phase::Ready;
  }
  requestUpdate();
}

void HaPanelActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
    return;
  }

  if (phase == Phase::Connecting) {
    if (wifiUp()) {
      phase = Phase::Ready;
      const Command command = afterWifi;
      afterWifi = Command::None;
      if (config.status != HaConfigStatus::Ok || !config.hasToken) {
        showConfigBanner();
        dirty |= DirtyStatus;
        requestUpdate();
      } else {
        run(command == Command::None ? Command::FetchAll : command);
      }
    } else if (millis() > wifiDeadline) {
      phase = Phase::Offline;
      setBanner(Banner::Offline);
      dirty |= DirtyStatus;
      requestUpdate();
    }
    return;
  }

  // The first frame only paints "Working...". Fetch once that frame is up.
  if (phase == Phase::Ready && banner == Banner::Working && !painted) return;
  if (phase == Phase::Ready && banner == Banner::Working) {
    run(Command::FetchAll);
    return;
  }

  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTapped(x, y)) {
    const Focus hit = focusAt(layout(), x, y);
    if (hit != Focus::Count) {
      haptic_feedback::touchAction();
      activate(hit);
    }
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    activateFocused();
    return;
  }

  const bool nextEdge = mappedInput.wasPressed(MappedInputManager::Button::NavNext);
  const bool prevEdge = mappedInput.wasPressed(MappedInputManager::Button::NavPrevious);
  if (nextEdge || prevEdge) {
    moveFocus(nextEdge ? 1 : -1);
    return;
  }
  const unsigned long held = mappedInput.getHeldTime();
  if (held > 400 && millis() - lastNavMs >= kNavRepeatMs) {
    if (mappedInput.isPressed(MappedInputManager::Button::NavNext))
      moveFocus(1);
    else if (mappedInput.isPressed(MappedInputManager::Button::NavPrevious))
      moveFocus(-1);
  }
}

HaPanelActivity::PanelLayout HaPanelActivity::layout() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true);
  PanelLayout panel;
  panel.screenW = renderer.getScreenWidth();
  panel.screenH = renderer.getScreenHeight();
  const int left = safe.x + 4;
  const int width = std::max(1, safe.width - 8);
  const int top = metrics.topPadding + metrics.headerHeight + 6;
  const int bottom = safe.y + safe.height - 4;
  panel.status = {left, top, width, 40};
  panel.refresh = {left + width - 116, top + 4, 112, 32};
  const int gridTop = top + 48;
  const int gridH = std::max(2, bottom - gridTop);
  constexpr int gap = 8;
  const int tileW = std::max(1, (width - gap) / 2);
  const int tileH = std::max(1, (gridH - gap) / 2);
  panel.tiles[0] = {left, gridTop, tileW, tileH};
  panel.tiles[1] = {left + tileW + gap, gridTop, width - tileW - gap, tileH};
  panel.tiles[2] = {left, gridTop + tileH + gap, tileW, gridH - tileH - gap};
  panel.tiles[3] = {left + tileW + gap, gridTop + tileH + gap, width - tileW - gap, gridH - tileH - gap};

  const Box dimmerBody = insetBox(panel.tiles[0], 6, 0);
  Box dimmerButtons{dimmerBody.x, dimmerBody.y + kTitleBand, dimmerBody.w, std::max(1, dimmerBody.h - kTitleBand - 6)};
  splitColumns(dimmerButtons, panel.dimmerMinus, panel.dimmerCenter, panel.dimmerPlus);

  const Box blindsBody = insetBox(panel.tiles[1], 6, 0);
  const int rowH = std::min(kButtonRow, std::max(1, blindsBody.h / 2));
  Box blindButtons{blindsBody.x, blindsBody.y + blindsBody.h - rowH - 4, blindsBody.w, rowH};
  splitColumns(blindButtons, panel.blindsOpen, panel.blindsClose, panel.blindsStop);

  panel.evening = insetBox(panel.tiles[2], 8, kTitleBand);
  panel.evening.h = std::max(1, panel.tiles[2].h - kTitleBand - 8);
  return panel;
}

HaPanelActivity::Focus HaPanelActivity::focusAt(const PanelLayout& panel, const int x, const int y) const {
  if (panel.refresh.contains(x, y)) return Focus::Refresh;
  if (panel.dimmerMinus.contains(x, y)) return Focus::DimmerMinus;
  if (panel.dimmerPlus.contains(x, y)) return Focus::DimmerPlus;
  if (panel.dimmerCenter.contains(x, y)) return Focus::DimmerCenter;
  if (panel.blindsOpen.contains(x, y)) return Focus::BlindsOpen;
  if (panel.blindsClose.contains(x, y)) return Focus::BlindsClose;
  if (panel.blindsStop.contains(x, y)) return Focus::BlindsStop;
  if (panel.evening.contains(x, y)) return Focus::Evening;
  return Focus::Count;
}

void HaPanelActivity::drawLabel(const Box& box, const char* text, const bool black, const bool bold) const {
  const auto style = bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
  const int font = UI_12_FONT_ID;
  const int width = renderer.getTextWidth(font, text, style);
  const int height = renderer.getLineHeight(font);
  const int tx = box.x + std::max(0, (box.w - width) / 2);
  const int ty = box.y + std::max(0, (box.h - height) / 2);
  renderer.drawText(font, tx, ty, text, black, style);
}

void HaPanelActivity::drawButton(const Box& box, const char* text, const bool focused) const {
  if (focused) {
    renderer.fillRect(box.x, box.y, box.w, box.h, true);
  } else {
    renderer.fillRect(box.x, box.y, box.w, box.h, false);
    renderer.drawRect(box.x, box.y, box.w, box.h, true);
  }
  const std::string label = renderer.truncatedText(UI_12_FONT_ID, text, std::max(1, box.w - 4), EpdFontFamily::BOLD);
  drawLabel(box, label.c_str(), !focused, true);
}

void HaPanelActivity::drawStatus(const PanelLayout& panel) const {
  renderer.fillRect(panel.status.x, panel.status.y, panel.status.w, panel.status.h, false);
  const int textWidth = std::max(1, panel.refresh.x - panel.status.x - 8);
  const std::string label = renderer.truncatedText(UI_10_FONT_ID, bannerText, textWidth);
  const int textY = panel.status.y + (panel.status.h - renderer.getLineHeight(UI_10_FONT_ID)) / 2;
  renderer.drawText(UI_10_FONT_ID, panel.status.x + 2, textY, label.c_str());
  drawButton(panel.refresh, tr(STR_HA_REFRESH), focus == Focus::Refresh);
}

void HaPanelActivity::drawDimmer(const PanelLayout& panel) const {
  const Box& tile = panel.tiles[0];
  renderer.fillRect(tile.x, tile.y, tile.w, tile.h, false);
  renderer.drawRect(tile.x, tile.y, tile.w, tile.h, 2, true);
  renderer.drawText(UI_10_FONT_ID, tile.x + 8, tile.y + 6, tr(STR_HA_DIMMER), true, EpdFontFamily::BOLD);
  char line[24];
  const char* error = stateLine(dimmer, line, sizeof(line));
  const char* centerText = error;
  if (error == nullptr) {
    if (dimmer.percent >= 0) {
      snprintf(line, sizeof(line), "%d%%", dimmer.percent);
      centerText = line;
    } else {
      centerText = dimmer.on ? tr(STR_HA_ON) : tr(STR_HA_OFF);
    }
  }
  drawButton(panel.dimmerMinus, "-", focus == Focus::DimmerMinus);
  drawButton(panel.dimmerCenter, centerText, focus == Focus::DimmerCenter && error == nullptr);
  drawButton(panel.dimmerPlus, "+", focus == Focus::DimmerPlus);
}

void HaPanelActivity::drawBlinds(const PanelLayout& panel) const {
  const Box& tile = panel.tiles[1];
  renderer.fillRect(tile.x, tile.y, tile.w, tile.h, false);
  renderer.drawRect(tile.x, tile.y, tile.w, tile.h, 2, true);
  renderer.drawText(UI_10_FONT_ID, tile.x + 8, tile.y + 6, tr(STR_HA_BLINDS), true, EpdFontFamily::BOLD);
  char line[32];
  const char* error = stateLine(blinds, line, sizeof(line));
  if (error != nullptr) {
    renderer.drawText(UI_12_FONT_ID, tile.x + 8, tile.y + 28, error);
  } else if (blinds.percent >= 0) {
    snprintf(line, sizeof(line), "%s %d", tr(STR_HA_TILT), blinds.percent);
    renderer.drawText(UI_12_FONT_ID, tile.x + 8, tile.y + 28, line, true, EpdFontFamily::BOLD);
  } else if (blinds.text[0] != '\0') {
    renderer.drawText(UI_12_FONT_ID, tile.x + 8, tile.y + 28, blinds.text);
  }
  drawButton(panel.blindsOpen, tr(STR_OPEN), focus == Focus::BlindsOpen);
  drawButton(panel.blindsClose, tr(STR_HA_CLOSE), focus == Focus::BlindsClose);
  drawButton(panel.blindsStop, tr(STR_HA_STOP), focus == Focus::BlindsStop);
}

void HaPanelActivity::drawEvening(const PanelLayout& panel) const {
  const Box& tile = panel.tiles[2];
  renderer.fillRect(tile.x, tile.y, tile.w, tile.h, false);
  renderer.drawRect(tile.x, tile.y, tile.w, tile.h, 2, true);
  renderer.drawText(UI_10_FONT_ID, tile.x + 8, tile.y + 6, tr(STR_HA_EVENING), true, EpdFontFamily::BOLD);
  char line[24];
  const char* error = stateLine(evening, line, sizeof(line));
  if (error != nullptr) {
    drawButton(panel.evening, error, focus == Focus::Evening);
  } else {
    drawButton(panel.evening, evening.on ? tr(STR_HA_ON) : tr(STR_HA_OFF), focus == Focus::Evening);
  }
}

void HaPanelActivity::drawWater(const PanelLayout& panel) const {
  const Box& tile = panel.tiles[3];
  renderer.fillRect(tile.x, tile.y, tile.w, tile.h, false);
  renderer.drawRect(tile.x, tile.y, tile.w, tile.h, 2, true);
  renderer.drawText(UI_10_FONT_ID, tile.x + 8, tile.y + 6, tr(STR_HA_WATER), true, EpdFontFamily::BOLD);
  char flow[48];
  char daily[48];
  const char* flowError = stateLine(waterFlow, flow, sizeof(flow));
  const char* dailyError = stateLine(waterDaily, daily, sizeof(daily));
  if (flowError == nullptr) {
    snprintf(flow, sizeof(flow), "%s %s", waterFlow.text, waterFlow.unit);
  }
  if (dailyError == nullptr) {
    snprintf(daily, sizeof(daily), "%s %s", waterDaily.text, waterDaily.unit);
  }
  const int caption = renderer.getLineHeight(UI_10_FONT_ID);
  const int value = renderer.getLineHeight(UI_12_FONT_ID);
  int y = tile.y + 30;
  renderer.drawText(UI_10_FONT_ID, tile.x + 8, y, tr(STR_HA_FLOW));
  y += caption;
  renderer.drawText(UI_12_FONT_ID, tile.x + 8, y, flow, true, EpdFontFamily::BOLD);
  y += value + 8;
  renderer.drawText(UI_10_FONT_ID, tile.x + 8, y, tr(STR_HA_TODAY));
  y += caption;
  renderer.drawText(UI_12_FONT_ID, tile.x + 8, y, daily, true, EpdFontFamily::BOLD);
}

void HaPanelActivity::drawChrome(const PanelLayout& panel) const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, panel.screenW, metrics.headerHeight}, tr(STR_HA_PANEL));
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void HaPanelActivity::render(RenderLock&&) {
  const PanelLayout panel = layout();
  const bool full = !painted || dirty == DirtyAll || panel.screenW != paintedW || panel.screenH != paintedH;
  if (full) {
    drawChrome(panel);
    drawStatus(panel);
    drawDimmer(panel);
    drawBlinds(panel);
    drawEvening(panel);
    drawWater(panel);
    renderer.displayBuffer(painted ? HalDisplay::FAST_REFRESH : HalDisplay::HALF_REFRESH);
  } else {
    // FAST_REFRESH is the differential waveform: pixels left untouched in the
    // framebuffer stay on the panel. HalDisplay does not expose a windowed update.
    if ((dirty & DirtyStatus) != 0) drawStatus(panel);
    if ((dirty & DirtyDimmer) != 0) drawDimmer(panel);
    if ((dirty & DirtyBlinds) != 0) drawBlinds(panel);
    if ((dirty & DirtyEvening) != 0) drawEvening(panel);
    if ((dirty & DirtyWater) != 0) drawWater(panel);
    if (dirty != DirtyNone) renderer.displayBuffer(HalDisplay::FAST_REFRESH);
  }
  painted = true;
  paintedW = panel.screenW;
  paintedH = panel.screenH;
  dirty = DirtyNone;
}
