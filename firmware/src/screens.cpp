#include "screens.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "screen_fonts.h"

namespace screens {

namespace {

constexpr float kPi = 3.14159265f;

constexpr uint16_t rgb(uint32_t hex) {
  return ((hex >> 8) & 0xF800) | ((hex >> 5) & 0x07E0) | ((hex >> 3) & 0x001F);
}

// 1a Dot ring palette.
constexpr uint32_t kDotLow = 0xAEBF92;   // first lit dot (sage)
constexpr uint32_t kDotHigh = 0xF6A06B;  // last lit dot (terracotta)
constexpr uint16_t kRingBg = rgb(0x201E1D);
constexpr uint16_t kDotOff = rgb(0x3A3631);
constexpr uint16_t kDotMuted = rgb(0x645C50);
constexpr uint16_t kNumOn = rgb(0xFFF2EB);
constexpr uint16_t kNumMutedA = rgb(0x82796A);
constexpr uint16_t kRoomA = rgb(0xDCD3C4);
constexpr uint16_t kIconOnA = rgb(0xCCDBB2);
constexpr uint16_t kLabel = rgb(0xF6A06B);  // "VOLUME" / "MUTED"

// 1c Fill level palette.
constexpr uint16_t kFillBg = rgb(0xF5EAD8);
constexpr uint16_t kFillOn = rgb(0xAEBF92);
constexpr uint16_t kFillMuted = rgb(0xDCD3C4);
constexpr uint16_t kNumOnC = rgb(0x201E1D);
constexpr uint16_t kNumMutedC = rgb(0x645C50);
constexpr uint16_t kRoomC = rgb(0x645C50);
constexpr uint16_t kIconC = rgb(0x201E1D);
constexpr uint16_t kMutedLabelC = rgb(0x8C491A);

// 1a geometry: 40 dots on r=106 from -135 to +135 degrees (0 = 12 o'clock).
constexpr int kDots = 40;
constexpr float kDotRadius = 4.3f;
constexpr float kDotOrbit = 106.0f;

// 1c geometry: surface at y = 232 - volume * 224 / 100, sine wave 4 px / 60 px.
constexpr float kWaveAmplitude = 4.0f;
constexpr float kWaveLength = 60.0f;

// Room name: the widest it may be drawn, so it stays clear of the round
// edge (fill level) or the dot ring.
constexpr int kRoomMaxWidthDotRing = 150;
constexpr int kRoomMaxWidthFillLevel = 164;
constexpr int kRoomScrollGap = 40;        // px between the end and the repeated start
constexpr int kRoomScrollFade = 12;       // px faded out at both clip edges
constexpr uint32_t kScrollStepMs = 40;    // 25 px per second
constexpr uint32_t kScrollHoldMs = 1500;  // pause with the start of the name visible

// Lucide icons are drawn with a 2.75 px stroke.
constexpr float kIconHalfStroke = 1.375f;

float clamp01(float v) {
  return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

uint8_t coverage(float v) {
  return (uint8_t)(clamp01(v) * 255.0f + 0.5f);
}

uint16_t lerpColor(uint32_t a, uint32_t b, float t) {
  uint32_t out = 0;
  for (int shift = 16; shift >= 0; shift -= 8) {
    float ca = (a >> shift) & 0xFF;
    float cb = (b >> shift) & 0xFF;
    out |= (uint32_t)(ca + (cb - ca) * t + 0.5f) << shift;
  }
  return rgb(out);
}

void dotCenter(int index, float &x, float &y) {
  float deg = -135.0f + 270.0f * index / (kDots - 1);
  float rad = deg * kPi / 180.0f;
  x = 120.0f + kDotOrbit * sinf(rad);
  y = 120.0f - kDotOrbit * cosf(rad);
}

int litDots(int volume) {
  return volume <= 0 ? 0 : (int)lroundf(volume / 100.0f * kDots);
}

float segmentDistance(float px, float py, float x0, float y0, float x1, float y1) {
  float dx = x1 - x0, dy = y1 - y0;
  float t = clamp01(((px - x0) * dx + (py - y0) * dy) / (dx * dx + dy * dy));
  return hypotf(px - (x0 + t * dx), py - (y0 + t * dy));
}

float arcDistance(float px, float py, float cx, float cy, float r, float fromDeg, float toDeg) {
  float deg = atan2f(py - cy, px - cx) * 180.0f / kPi;
  if (deg >= fromDeg && deg <= toDeg) {
    return fabsf(hypotf(px - cx, py - cy) - r);
  }
  float a = fromDeg * kPi / 180.0f, b = toDeg * kPi / 180.0f;
  return fminf(
      hypotf(px - (cx + r * cosf(a)), py - (cy + r * sinf(a))),
      hypotf(px - (cx + r * cosf(b)), py - (cy + r * sinf(b))));
}

// Lucide "volume-2" speaker body, simplified to a polygon in its 24x24 box.
constexpr float kSpeaker[][2] = {
    {11.0f, 4.7f}, {10.4f, 4.3f}, {6.4f, 7.6f}, {5.4f, 8.0f}, {3.0f, 8.0f}, {2.0f, 9.0f},
    {2.0f, 15.0f}, {3.0f, 16.0f}, {5.4f, 16.0f}, {6.4f, 16.4f}, {10.4f, 19.7f}, {11.0f, 19.3f},
};

const Glyph *findGlyph(const Font &font, char c) {
  if (font.map) {
    const char *at = strchr(font.map, c);
    return (c && at) ? &font.glyphs[at - font.map] : nullptr;
  }
  uint8_t code = (uint8_t)c;
  return (code >= font.first && code <= font.last) ? &font.glyphs[code - font.first] : nullptr;
}

float textWidth(const Font &font, const char *text, int spacing) {
  float width = 0.0f;
  int count = 0;
  for (const char *c = text; *c; c++) {
    const Glyph *glyph = findGlyph(font, *c);
    if (glyph) {
      width += glyph->advance / 16.0f;
      count++;
    }
  }
  return count ? width + spacing * (count - 1) : 0.0f;
}

}  // namespace

Renderer::Renderer(Design design, RoomOverflow overflow, FlushFn flush, IdleFn idle, void *ctx)
    : design_(design), overflow_(overflow), flush_(flush), idle_(idle), ctx_(ctx) {}

void Renderer::invalidate() {
  scene_ = Scene::None;
}

void Renderer::drawMain(const MainView &requested) {
  MainView view = requested;
  view.volume = view.volume < 0 ? -1 : (view.volume > 100 ? 100 : view.volume);

  const char *room = view.room ? view.room : "";
  char volumeText[sizeof(volumeText_)];
  if (view.volume >= 0) {
    snprintf(volumeText, sizeof(volumeText), "%d", view.volume);
  } else {
    strcpy(volumeText, "--");
  }

  bool roomChanged = strncmp(room, room_, kMaxRoomLength) != 0;
  bool full = scene_ != Scene::Main || view.muted != view_.muted || roomChanged;
  bool volumeChanged = strcmp(volumeText, volumeText_) != 0;

  if (!full && !volumeChanged) {
    return;
  }

  int top = kSize, bottom = 0;
  if (!full) {
    const Font &numberFont = design_ == Design::DotRing ? FONT_NUMBER_60 : FONT_NUMBER_76;
    int baseline = design_ == Design::DotRing ? 158 : 146;
    textRows(numberFont, volumeText_, baseline, top, bottom);
    textRows(numberFont, volumeText, baseline, top, bottom);

    if (design_ == Design::DotRing) {
      int litOld = litDots(view_.volume), litNew = litDots(view.volume);
      for (int i = 0; i < kDots; i++) {
        if ((i < litOld) != (i < litNew)) {
          dotRows(i, top, bottom);
        }
      }
    } else {
      int surfaceOld = fillSurface(view_.volume), surfaceNew = fillSurface(view.volume);
      int margin = (int)kWaveAmplitude + 2;
      int lo = (surfaceOld < surfaceNew ? surfaceOld : surfaceNew) - margin;
      int hi = (surfaceOld > surfaceNew ? surfaceOld : surfaceNew) + margin;
      if (lo < top) top = lo;
      if (hi > bottom) bottom = hi;
    }
  }

  view_ = view;
  strncpy(room_, room, kMaxRoomLength);
  room_[kMaxRoomLength] = '\0';
  view_.room = room_;
  if (roomChanged) {
    layoutRoom();
  }
  strcpy(volumeText_, volumeText);
  scene_ = Scene::Main;

  if (full) {
    renderRows(0, kSize);
  } else {
    renderRows(top, bottom);
  }
}

void Renderer::tick(uint32_t nowMs) {
  if (scene_ != Scene::Main || !roomScrolls_) {
    return;
  }

  if (scrollHoldPending_) {
    scrollHoldPending_ = false;
    scrollHoldUntil_ = nowMs + kScrollHoldMs;
  }
  if ((int32_t)(nowMs - scrollHoldUntil_) < 0 || nowMs - lastScrollStep_ < kScrollStepMs) {
    return;
  }

  lastScrollStep_ = nowMs;
  scrollOffset_++;
  if (scrollOffset_ >= roomWidth_ + kRoomScrollGap) {
    scrollOffset_ = 0;
    scrollHoldPending_ = true;
  }

  int baseline = design_ == Design::DotRing ? 102 : 62;
  int top = kSize, bottom = 0;
  textRows(FONT_ROOM_15, room_, baseline, top, bottom);
  renderRows(top, bottom);
}

void Renderer::layoutRoom() {
  int maxWidth = design_ == Design::DotRing ? kRoomMaxWidthDotRing : kRoomMaxWidthFillLevel;
  strcpy(roomShown_, room_);
  roomWidth_ = (int)ceilf(textWidth(FONT_ROOM_15, room_, 0));
  roomScrolls_ = false;
  scrollOffset_ = 0;
  scrollHoldPending_ = true;

  if (roomWidth_ <= maxWidth) {
    return;
  }

  if (overflow_ == RoomOverflow::Scroll) {
    roomScrolls_ = true;
    return;
  }

  // Drop characters (and trailing spaces) until the name plus "..." fits.
  size_t length = strlen(room_);
  while (length > 0) {
    length--;
    while (length > 0 && room_[length - 1] == ' ') {
      length--;
    }
    memcpy(roomShown_, room_, length);
    strcpy(roomShown_ + length, "...");
    if (textWidth(FONT_ROOM_15, roomShown_, 0) <= maxWidth) {
      break;
    }
  }
}

void Renderer::drawRoom(int baseline, uint16_t color) {
  if (!roomScrolls_) {
    text(FONT_ROOM_15, roomShown_, 120, baseline, color);
    return;
  }

  int maxWidth = design_ == Design::DotRing ? kRoomMaxWidthDotRing : kRoomMaxWidthFillLevel;
  int left = 120 - maxWidth / 2, right = left + maxWidth;
  float x = left - scrollOffset_;
  textAt(FONT_ROOM_15, room_, x, baseline, color, 0, left, right, kRoomScrollFade);
  textAt(FONT_ROOM_15, room_, x + roomWidth_ + kRoomScrollGap, baseline, color, 0, left, right,
         kRoomScrollFade);
}

void Renderer::drawStatus(const StatusView &view) {
  status_ = view;
  scene_ = Scene::Status;
  renderRows(0, kSize);
}

void Renderer::renderRows(int top, int bottom) {
  if (top < 0) top = 0;
  if (bottom > kSize) bottom = kSize;

  for (int y = top; y < bottom; y += kBandRows) {
    bandTop_ = y;
    bandRows_ = bottom - y < kBandRows ? bottom - y : kBandRows;

    if (scene_ == Scene::Main) {
      renderMainBand();
    } else {
      renderStatusBand();
    }

    flush_(bandTop_, bandRows_, band_, ctx_);

    if (idle_ && y + kBandRows < bottom) {
      idle_(ctx_);
    }
  }
}

void Renderer::renderMainBand() {
  if (design_ == Design::DotRing) {
    renderDotRing();
  } else {
    renderFillLevel();
  }
}

void Renderer::renderDotRing() {
  bool muted = view_.muted;
  int lit = litDots(view_.volume);

  clear(kRingBg);
  for (int i = 0; i < kDots; i++) {
    float x, y;
    dotCenter(i, x, y);
    uint16_t color = kDotOff;
    if (i < lit) {
      color = muted ? kDotMuted : lerpColor(kDotLow, kDotHigh, (float)i / (kDots - 1));
    }
    disc(x, y, kDotRadius, color);
  }

  speakerIcon(108, 50, muted ? kLabel : kIconOnA, muted);
  drawRoom(102, kRoomA);
  text(FONT_NUMBER_60, volumeText_, 120, 158, muted ? kNumMutedA : kNumOn);
  text(FONT_LABEL_11, muted ? "MUTED" : "VOLUME", 120, 184, kLabel, 2);
}

void Renderer::renderFillLevel() {
  bool muted = view_.muted;
  float level = 232.0f - (view_.volume > 0 ? view_.volume : 0) * 224.0f / 100.0f;
  float amplitude = muted ? 0.0f : kWaveAmplitude;
  uint16_t fill = muted ? kFillMuted : kFillOn;

  // One wavelength of the surface, sampled at pixel centres.
  static float wave[(int)kWaveLength];
  static bool waveReady = false;
  if (!waveReady) {
    for (int x = 0; x < (int)kWaveLength; x++) {
      wave[x] = sinf((x + 0.5f) / kWaveLength * 2.0f * kPi);
    }
    waveReady = true;
  }

  clear(kFillBg);
  int bandBottom = bandTop_ + bandRows_;
  for (int x = 0; x < kSize; x++) {
    float surface = level + amplitude * wave[x % (int)kWaveLength];
    int edge = (int)floorf(surface);
    if (edge >= bandBottom) {
      continue;
    }
    // The pixel containing the surface is partly covered.
    blend(x, edge, fill, coverage((edge + 1) - surface));
    for (int y = edge + 1 < bandTop_ ? bandTop_ : edge + 1; y < bandBottom; y++) {
      band_[(y - bandTop_) * kSize + x] = fill;
    }
  }

  drawRoom(62, kRoomC);
  text(FONT_NUMBER_76, volumeText_, 120, 146, muted ? kNumMutedC : kNumOnC);
  speakerIcon(108, 166, kIconC, muted);
  if (muted) {
    text(FONT_LABEL_11, "MUTED", 120, 212, kMutedLabelC, 2);
  }
}

void Renderer::renderStatusBand() {
  const char *title = status_.title ? status_.title : "";
  const char *message = status_.message ? status_.message : "";
  const char *detail = status_.detail ? status_.detail : "";

  if (design_ == Design::DotRing) {
    clear(kRingBg);
    for (int i = 0; i < kDots; i++) {
      float x, y;
      dotCenter(i, x, y);
      disc(x, y, kDotRadius, kDotOff);
    }
    text(FONT_LABEL_11, title, 120, 96, kLabel, 2);
    text(FONT_TITLE_20, message, 120, 130, kNumOn);
    text(FONT_ROOM_15, detail, 120, 156, kRoomA);
  } else {
    clear(kFillBg);
    for (int y = bandTop_; y < bandTop_ + bandRows_; y++) {
      if (y >= 200) {
        for (int x = 0; x < kSize; x++) {
          blend(x, y, kFillMuted, 255);
        }
      }
    }
    text(FONT_LABEL_11, title, 120, 96, kMutedLabelC, 2);
    text(FONT_TITLE_20, message, 120, 130, kNumOnC);
    text(FONT_ROOM_15, detail, 120, 156, kRoomC);
  }
}

void Renderer::textRows(const Font &font, const char *text, int baseline, int &top, int &bottom) const {
  for (const char *c = text; *c; c++) {
    const Glyph *glyph = findGlyph(font, *c);
    if (!glyph || !glyph->height) {
      continue;
    }
    int glyphTop = baseline + glyph->top;
    int glyphBottom = glyphTop + glyph->height;
    if (glyphTop < top) top = glyphTop;
    if (glyphBottom > bottom) bottom = glyphBottom;
  }
}

void Renderer::dotRows(int index, int &top, int &bottom) const {
  float x, y;
  dotCenter(index, x, y);
  int dotTop = (int)floorf(y - kDotRadius - 1.0f);
  int dotBottom = (int)ceilf(y + kDotRadius + 1.0f);
  if (dotTop < top) top = dotTop;
  if (dotBottom > bottom) bottom = dotBottom;
}

int Renderer::fillSurface(int volume) const {
  return (int)(232.0f - (volume > 0 ? volume : 0) * 224.0f / 100.0f);
}

// -----------------------------------------------------------------------------
// Band primitives
// -----------------------------------------------------------------------------

void Renderer::clear(uint16_t color) {
  for (int i = 0; i < kSize * bandRows_; i++) {
    band_[i] = color;
  }
}

void Renderer::blend(int x, int y, uint16_t color, uint8_t alpha) {
  if (x < 0 || x >= kSize || y < bandTop_ || y >= bandTop_ + bandRows_ || alpha == 0) {
    return;
  }

  uint16_t &dst = band_[(y - bandTop_) * kSize + x];
  if (alpha == 255) {
    dst = color;
    return;
  }

  int r = (dst >> 11) & 0x1F, g = (dst >> 5) & 0x3F, b = dst & 0x1F;
  int sr = (color >> 11) & 0x1F, sg = (color >> 5) & 0x3F, sb = color & 0x1F;
  r += ((sr - r) * alpha + 127) / 255;
  g += ((sg - g) * alpha + 127) / 255;
  b += ((sb - b) * alpha + 127) / 255;
  dst = (uint16_t)((r << 11) | (g << 5) | b);
}

void Renderer::disc(float cx, float cy, float r, uint16_t color) {
  int y0 = (int)floorf(cy - r - 1.0f), y1 = (int)ceilf(cy + r + 1.0f);
  if (y0 < bandTop_) y0 = bandTop_;
  if (y1 >= bandTop_ + bandRows_) y1 = bandTop_ + bandRows_ - 1;
  if (y0 > y1) {
    return;
  }
  int x0 = (int)floorf(cx - r - 1.0f), x1 = (int)ceilf(cx + r + 1.0f);
  float inner = (r - 0.5f) * (r - 0.5f), outer = (r + 0.5f) * (r + 0.5f);

  for (int y = y0; y <= y1; y++) {
    float dy = y + 0.5f - cy;
    for (int x = x0; x <= x1; x++) {
      float dx = x + 0.5f - cx;
      float d2 = dx * dx + dy * dy;
      if (d2 <= inner) {
        blend(x, y, color, 255);
      } else if (d2 < outer) {
        blend(x, y, color, coverage(r + 0.5f - sqrtf(d2)));
      }
    }
  }
}

void Renderer::speakerIcon(int ox, int oy, uint16_t color, bool muted) {
  // Coverage masks for both icons, computed once: the 24x24 box plus room
  // for the stroke on every side.
  constexpr int kMargin = 2;
  constexpr int kBox = 24 + 2 * kMargin;
  static uint8_t masks[2][kBox * kBox];
  static bool ready[2] = {false, false};

  uint8_t *mask = masks[muted ? 1 : 0];
  if (!ready[muted ? 1 : 0]) {
    const int points = sizeof(kSpeaker) / sizeof(kSpeaker[0]);
    for (int row = 0; row < kBox; row++) {
      for (int col = 0; col < kBox; col++) {
        float px = col - kMargin + 0.5f, py = row - kMargin + 0.5f;
        float d = 1e9f;

        for (int i = 0; i < points; i++) {
          const float *a = kSpeaker[i];
          const float *b = kSpeaker[(i + 1) % points];
          d = fminf(d, segmentDistance(px, py, a[0], a[1], b[0], b[1]));
        }

        if (muted) {
          d = fminf(d, segmentDistance(px, py, 22.0f, 9.0f, 16.0f, 15.0f));
          d = fminf(d, segmentDistance(px, py, 16.0f, 9.0f, 22.0f, 15.0f));
        } else {
          d = fminf(d, arcDistance(px, py, 12.0f, 12.0f, 5.0f, -36.87f, 36.87f));
          d = fminf(d, arcDistance(px, py, 13.0f, 12.0f, 9.0f, -45.0f, 45.0f));
        }

        mask[row * kBox + col] = coverage(kIconHalfStroke + 0.5f - d);
      }
    }
    ready[muted ? 1 : 0] = true;
  }

  for (int row = 0; row < kBox; row++) {
    int y = oy - kMargin + row;
    if (y < bandTop_ || y >= bandTop_ + bandRows_) {
      continue;
    }
    for (int col = 0; col < kBox; col++) {
      blend(ox - kMargin + col, y, color, mask[row * kBox + col]);
    }
  }
}

void Renderer::text(const Font &font, const char *str, int centerX, int baseline, uint16_t color,
                    int spacing) {
  if (!str || !*str) {
    return;
  }
  float x = centerX - textWidth(font, str, spacing) / 2.0f;
  textAt(font, str, x, baseline, color, spacing, 0, kSize, 0);
}

void Renderer::textAt(const Font &font, const char *str, float pen, int baseline, uint16_t color,
                      int spacing, int clipLeft, int clipRight, int fade) {
  for (const char *c = str; *c; c++) {
    const Glyph *glyph = findGlyph(font, *c);
    if (!glyph) {
      continue;
    }

    int gx = (int)lroundf(pen) + glyph->left;
    int gy = baseline + glyph->top;
    int stride = (glyph->width + 1) / 2;
    pen += glyph->advance / 16.0f + spacing;

    if (gx + glyph->width <= clipLeft || gx >= clipRight) {
      continue;
    }

    for (int row = 0; row < glyph->height; row++) {
      int y = gy + row;
      if (y < bandTop_ || y >= bandTop_ + bandRows_) {
        continue;
      }
      const uint8_t *line = font.bitmap + glyph->offset + row * stride;
      for (int col = 0; col < glyph->width; col++) {
        int x = gx + col;
        uint8_t nibble = (line[col / 2] >> ((col & 1) ? 0 : 4)) & 0x0F;
        if (!nibble || x < clipLeft || x >= clipRight) {
          continue;
        }
        int alpha = nibble * 17;
        if (fade > 0) {
          int edge = x - clipLeft < clipRight - 1 - x ? x - clipLeft : clipRight - 1 - x;
          if (edge < fade) {
            alpha = alpha * (edge + 1) / (fade + 1);
          }
        }
        blend(x, y, color, (uint8_t)alpha);
      }
    }
  }
}

}  // namespace screens
