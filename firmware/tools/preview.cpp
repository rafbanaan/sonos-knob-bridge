// Renders the knob screens to PNG files on a desktop machine, using the same
// renderer as the firmware. Used for the screenshots in the README.
//
//   g++ -std=c++17 -O2 -I firmware/src -o preview
//       firmware/tools/preview.cpp firmware/src/screens.cpp
//   ./preview docs/screens

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "screens.h"

using screens::kSize;

static uint16_t frame[kSize * kSize];

static void flush(int y, int rows, const uint16_t *pixels, void *) {
  memcpy(&frame[y * kSize], pixels, sizeof(uint16_t) * kSize * rows);
}

// --- Minimal PNG writer (uncompressed deflate) -------------------------------

static uint32_t crc32(const uint8_t *data, size_t len, uint32_t crc = 0) {
  crc = ~crc;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1));
  }
  return ~crc;
}

static void put32(std::vector<uint8_t> &out, uint32_t v) {
  for (int s = 24; s >= 0; s -= 8) out.push_back((v >> s) & 0xFF);
}

static void chunk(std::vector<uint8_t> &out, const char *type, const std::vector<uint8_t> &data) {
  put32(out, data.size());
  std::vector<uint8_t> body(type, type + 4);
  body.insert(body.end(), data.begin(), data.end());
  out.insert(out.end(), body.begin(), body.end());
  put32(out, crc32(body.data(), body.size()));
}

static bool writePng(const std::string &path) {
  // RGBA rows, transparent outside the round panel.
  std::vector<uint8_t> raw;
  for (int y = 0; y < kSize; y++) {
    raw.push_back(0);
    for (int x = 0; x < kSize; x++) {
      uint16_t c = frame[y * kSize + x];
      float dx = x + 0.5f - kSize / 2.0f, dy = y + 0.5f - kSize / 2.0f;
      float edge = kSize / 2.0f + 0.5f - __builtin_sqrtf(dx * dx + dy * dy);
      uint8_t alpha = edge <= 0 ? 0 : (edge >= 1 ? 255 : (uint8_t)(edge * 255));
      raw.push_back(((c >> 11) & 0x1F) * 255 / 31);
      raw.push_back(((c >> 5) & 0x3F) * 255 / 63);
      raw.push_back((c & 0x1F) * 255 / 31);
      raw.push_back(alpha);
    }
  }

  std::vector<uint8_t> z = {0x78, 0x01};
  for (size_t pos = 0; pos < raw.size(); pos += 65535) {
    size_t len = raw.size() - pos < 65535 ? raw.size() - pos : 65535;
    z.push_back(pos + len == raw.size());
    z.push_back(len & 0xFF);
    z.push_back(len >> 8);
    z.push_back(~len & 0xFF);
    z.push_back((~len >> 8) & 0xFF);
    z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + len);
  }
  uint32_t a = 1, b = 0;
  for (uint8_t v : raw) {
    a = (a + v) % 65521;
    b = (b + a) % 65521;
  }
  put32(z, (b << 16) | a);

  std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  std::vector<uint8_t> header;
  put32(header, kSize);
  put32(header, kSize);
  header.insert(header.end(), {8, 6, 0, 0, 0});
  chunk(png, "IHDR", header);
  chunk(png, "IDAT", z);
  chunk(png, "IEND", {});

  FILE *f = fopen(path.c_str(), "wb");
  if (!f) {
    perror(path.c_str());
    return false;
  }
  fwrite(png.data(), 1, png.size(), f);
  fclose(f);
  printf("wrote %s\n", path.c_str());
  return true;
}

int main(int argc, char **argv) {
  std::string dir = argc > 1 ? argv[1] : ".";

  struct {
    screens::Design design;
    const char *name;
  } designs[] = {
      {screens::Design::DotRing, "dot-ring"},
      {screens::Design::FillLevel, "fill-level"},
  };

  for (auto &d : designs) {
    screens::Renderer renderer(d.design, screens::RoomOverflow::Ellipsis, flush);

    renderer.drawMain({38, false, "Kitchen"});
    if (!writePng(dir + "/" + d.name + ".png")) return 1;

    renderer.drawMain({38, true, "Kitchen"});
    if (!writePng(dir + "/" + d.name + "-muted.png")) return 1;

    // Exercise the partial redraw path: 38 -> 72 must match a full redraw.
    renderer.drawMain({38, false, "Kitchen"});
    renderer.drawMain({72, false, "Kitchen"});
    std::vector<uint16_t> partial(frame, frame + kSize * kSize);
    renderer.invalidate();
    renderer.drawMain({72, false, "Kitchen"});
    if (memcmp(partial.data(), frame, sizeof(frame)) != 0) {
      fprintf(stderr, "%s: partial redraw differs from full redraw\n", d.name);
      return 1;
    }

    renderer.drawMain({38, false, "Living Room + Kitchen + Garden"});
    if (!writePng(dir + "/" + d.name + "-long-name.png")) return 1;

    // Scrolling: every step must match a full redraw at the same offset.
    screens::Renderer scroller(d.design, screens::RoomOverflow::Scroll, flush);
    scroller.drawMain({38, false, "Living Room + Kitchen + Garden"});
    for (uint32_t now = 0; now < 12000; now += 40) {
      scroller.tick(now);
      std::vector<uint16_t> partial(frame, frame + kSize * kSize);
      scroller.invalidate();
      scroller.drawMain({38, false, "Living Room + Kitchen + Garden"});
      if (memcmp(partial.data(), frame, sizeof(frame)) != 0) {
        fprintf(stderr, "%s: scroll step at %u ms differs from full redraw\n", d.name, now);
        return 1;
      }
      if (now == 3000 && !writePng(dir + "/" + d.name + "-scroll.png")) return 1;
    }

    renderer.drawStatus({"SONOS KNOB", "No Wi-Fi", "reconnecting..."});
    if (!writePng(dir + "/" + d.name + "-status.png")) return 1;
  }
  return 0;
}
