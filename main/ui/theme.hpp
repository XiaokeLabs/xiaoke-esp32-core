#pragma once
#include <cstdint>

namespace base_ui {
constexpr uint16_t rgb565(unsigned rgb) {
  return ((((rgb >> 16) & 255) * 31 + 127) / 255 << 11) |
         ((((rgb >> 8) & 255) * 63 + 127) / 255 << 5) |
         (((rgb & 255) * 31 + 127) / 255);
}

struct Palette {
  uint16_t background, text, muted, surface, selected, accent, primary, on_primary;
  uint16_t secondary, line, danger;
};

inline constexpr Palette palette(bool mono, bool paper = false) {
  if (paper && mono)
    return {0xffff, 0, 0, 0xffff, 0, 0, 0, 0xffff, 0xffff, 0, 0};
  if (mono)
    return {0, 0xffff, 0xffff, 0, 0xffff, 0xffff, 0xffff, 0, 0, 0xffff, 0xffff};
// Apple HIG grouped surfaces and increased-contrast semantic accents.
// The light text tint is deeper for legibility on the grouped surface.
#if defined(XIAOKE_UI_DARK) && XIAOKE_UI_DARK
  return {rgb565(0x000000), rgb565(0xffffff), rgb565(0xaeaeb2),
          rgb565(0x1c1c1e), rgb565(0x2c2c2e), rgb565(0x5cb8ff),
          rgb565(0x1e6ef4), rgb565(0xffffff), rgb565(0x2c2c2e),
          rgb565(0x38383a), rgb565(0xff6165)};
#else
#if XIAOKE_UI_DARKER_CAPTION
  constexpr auto muted = rgb565(0x505056);
#else
  constexpr auto muted = rgb565(0x6c6c70);
#endif
  return {rgb565(0xf2f2f7), rgb565(0x000000), muted,
          rgb565(0xffffff), rgb565(0xe6f0ff), rgb565(0x005fcb),
          rgb565(0x1e6ef4), rgb565(0xffffff), rgb565(0xe5e5ea),
          rgb565(0xc6c6c8), rgb565(0xc51b2a)};
#endif
}

struct Box {
  int x, y, width, height;
  bool contains(int px, int py) const {
    return px >= x && px < x + width && py >= y && py < y + height;
  }
};
}
