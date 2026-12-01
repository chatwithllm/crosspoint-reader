#pragma once

#include "activities/Activity.h"
#include "network/HaPanelClient.h"

// 2x2 Home Assistant controls for the study. Wi-Fi is started in onEnter and
// stopped in onExit. Touch hits a control directly; page and front buttons
// move the highlight and Confirm runs it.
class HaPanelActivity final : public Activity {
 public:
  explicit HaPanelActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return true; }

 private:
  enum class Phase : uint8_t { Connecting, Offline, Ready };
  enum class Banner : uint8_t { Connecting, NoWifi, Offline, NoToken, BadUrl, Working, Updated, Error };
  enum class Focus : uint8_t {
    DimmerMinus,
    DimmerCenter,
    DimmerPlus,
    BlindsOpen,
    BlindsClose,
    BlindsStop,
    Evening,
    Refresh,
    Count
  };
  enum class Command : uint8_t {
    None,
    FetchAll,
    DimmerDown,
    DimmerUp,
    DimmerToggle,
    BlindsOpen,
    BlindsClose,
    BlindsStop,
    EveningToggle
  };
  enum Dirty : uint8_t {
    DirtyNone = 0,
    DirtyStatus = 1 << 0,
    DirtyDimmer = 1 << 1,
    DirtyBlinds = 1 << 2,
    DirtyEvening = 1 << 3,
    DirtyWater = 1 << 4,
    DirtyAll = 0xFF,
  };

  struct Box {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    bool contains(const int px, const int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
  };
  struct PanelLayout {
    int screenW = 0;
    int screenH = 0;
    Box status;
    Box refresh;
    Box tiles[4];
    Box dimmerMinus;
    Box dimmerCenter;
    Box dimmerPlus;
    Box blindsOpen;
    Box blindsClose;
    Box blindsStop;
    Box evening;
  };

  void wifiOff();
  bool wifiUp() const;
  bool joinSavedWifi();
  bool stopRequested();
  void setBanner(Banner next);
  void showConfigBanner();
  void noteClock();
  void moveFocus(int delta);
  void activateFocused();
  void activate(Focus target);
  void run(Command command);
  void markFocus(Focus target);
  static Box insetBox(Box box, int dx, int dy);
  static void splitColumns(Box area, Box& left, Box& mid, Box& right);
  PanelLayout layout() const;
  Focus focusAt(const PanelLayout& panel, int x, int y) const;
  void drawLabel(const Box& box, const char* text, bool black, bool bold = false) const;
  void drawButton(const Box& box, const char* text, bool focused) const;
  void drawStatus(const PanelLayout& panel) const;
  void drawDimmer(const PanelLayout& panel) const;
  void drawBlinds(const PanelLayout& panel) const;
  void drawEvening(const PanelLayout& panel) const;
  void drawWater(const PanelLayout& panel) const;
  void drawChrome(const PanelLayout& panel) const;

  HaConfig config{};
  HaState dimmer{};
  HaState blinds{};
  HaState evening{};
  HaState waterFlow{};
  HaState waterDaily{};
  Phase phase = Phase::Connecting;
  Banner banner = Banner::Connecting;
  Focus focus = Focus::DimmerCenter;
  Command afterWifi = Command::FetchAll;
  char bannerText[64]{};
  char clockText[8]{"--:--"};
  unsigned long wifiDeadline = 0;
  unsigned long lastNavMs = 0;
  uint8_t dirty = DirtyAll;
  bool painted = false;
  int paintedW = 0;
  int paintedH = 0;
};
