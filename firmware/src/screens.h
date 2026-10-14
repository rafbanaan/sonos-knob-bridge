#pragma once

// Screen renderer for the 240x240 GC9A01 round display.
//
// Plain C++ without Arduino dependencies, so the same code also runs on a
// desktop machine to render the README previews (see tools/preview.cpp).
//
// The screen is drawn in horizontal bands into a small RAM buffer; each band
// is handed to a flush callback that pushes it to the panel. Volume changes
// only redraw the rows that actually changed.

#include <stdint.h>

namespace screens {

constexpr int kSize = 240;
constexpr int kBandRows = 20;
constexpr int kMaxRoomLength = 64;

enum class Design : uint8_t {
  DotRing = 1,    // 1a: ring of 40 dots, dark background
  FillLevel = 2,  // 1c: liquid level rising with the volume, light background
};

// What to do with a room name wider than the space available for it.
enum class RoomOverflow : uint8_t {
  Ellipsis = 1,  // cut it off and end with "..."
  Scroll = 2,    // scroll it sideways (call Renderer::tick() from the main loop)
};

struct Glyph {
  uint32_t offset;   // into the font bitmap, 4 bits per pixel
  uint8_t width;
  uint8_t height;
  uint16_t advance;  // 1/16 px
  int8_t left;       // from the pen position
  int8_t top;        // from the baseline (negative is above)
};

struct Font {
  const uint8_t *bitmap;
  const Glyph *glyphs;
  const char *map;  // characters in glyph order, or nullptr for first..last
  uint8_t first;
  uint8_t last;
};

struct MainView {
  int volume;  // 0..100, or negative when unknown
  bool muted;
  const char *room;
};

struct StatusView {
  const char *title;
  const char *message;
  const char *detail;
};

// Receives finished rows of RGB565 pixels (native byte order, kSize per row).
typedef void (*FlushFn)(int y, int rows, const uint16_t *pixels, void *ctx);
// Called between bands so the encoder keeps being read during a redraw.
typedef void (*IdleFn)(void *ctx);

class Renderer {
 public:
  Renderer(Design design, RoomOverflow overflow, FlushFn flush, IdleFn idle = nullptr,
           void *ctx = nullptr);

  // Draws the volume screen, redrawing only what changed since the last call.
  void drawMain(const MainView &view);
  // Draws a full-screen status message (boot, Wi-Fi, bridge errors).
  void drawStatus(const StatusView &view);
  // Forces the next drawMain() to redraw the whole screen.
  void invalidate();
  // Advances a scrolling room name; redraws its rows when it moved. Cheap to
  // call every loop iteration.
  void tick(uint32_t nowMs);

 private:
  enum class Scene : uint8_t { None, Main, Status };

  void renderRows(int top, int bottom);
  void renderMainBand();
  void renderDotRing();
  void renderFillLevel();
  void renderStatusBand();

  void layoutRoom();
  void drawRoom(int baseline, uint16_t color);
  void textRows(const Font &font, const char *text, int baseline, int &top, int &bottom) const;
  void dotRows(int index, int &top, int &bottom) const;
  int fillSurface(int volume) const;

  // Band primitives (clipped to the current band).
  void clear(uint16_t color);
  void blend(int x, int y, uint16_t color, uint8_t alpha);
  void disc(float cx, float cy, float r, uint16_t color);
  void speakerIcon(int x, int y, uint16_t color, bool muted);
  void text(const Font &font, const char *text, int centerX, int baseline, uint16_t color, int spacing = 0);
  void textAt(const Font &font, const char *text, float x, int baseline, uint16_t color, int spacing,
              int clipLeft, int clipRight, int fade);

  Design design_;
  RoomOverflow overflow_;
  FlushFn flush_;
  IdleFn idle_;
  void *ctx_;

  Scene scene_ = Scene::None;
  MainView view_ = {-1, false, nullptr};
  char room_[kMaxRoomLength + 1] = {0};
  char roomShown_[kMaxRoomLength + 4] = {0};  // room_, possibly cut off with "..."
  int roomWidth_ = 0;
  bool roomScrolls_ = false;
  int scrollOffset_ = 0;
  bool scrollHoldPending_ = false;
  uint32_t scrollHoldUntil_ = 0;
  uint32_t lastScrollStep_ = 0;
  char volumeText_[12] = {0};
  StatusView status_ = {nullptr, nullptr, nullptr};

  int bandTop_ = 0;
  int bandRows_ = 0;
  uint16_t band_[kSize * kBandRows];
};

}  // namespace screens
