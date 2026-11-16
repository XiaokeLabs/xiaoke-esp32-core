#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

// The Hub rasterizes each icon to a 16x16 indexed thumbnail. The palette is
// RGB565 in little-endian byte order. Two consecutive pixels share one byte.
struct CardIcon {
  static constexpr int side = 16;
  static constexpr size_t bytes = 32 + side * side / 2;
  enum State : uint8_t { Unspecified, Missing, Available };
  State state = Unspecified;
  uint8_t data[bytes]{};

  uint16_t pixel(int x, int y) const {
    const unsigned i = y * side + x;
    const unsigned color = (data[32 + i / 2] >> (4 * (i % 2))) & 15;
    return data[2 * color] | uint16_t(data[2 * color + 1]) << 8;
  }

  // Absent fields from a Hub without image support leave cached art intact.
  // A deliberate empty string removes art from a previously published card.
  void parse(const char *encoded) {
    *this = {};
    if (!encoded) return;
    if (!*encoded) { state = Missing; return; }
    constexpr size_t characters = (bytes + 2) / 3 * 4;
    if (std::strlen(encoded) != characters || encoded[characters - 2] != '=' ||
        encoded[characters - 1] != '=') return;
    unsigned accumulator = 0, bits = 0;
    size_t index = 0;
    for (size_t i = 0; i < characters - 2; ++i) {
      const char c = encoded[i];
      const int value = c >= 'A' && c <= 'Z' ? c - 'A'
                      : c >= 'a' && c <= 'z' ? c - 'a' + 26
                      : c >= '0' && c <= '9' ? c - '0' + 52
                      : c == '+' ? 62 : c == '/' ? 63 : -1;
      if (value < 0) return;
      accumulator = (accumulator << 6) | unsigned(value);
      bits += 6;
      if (bits >= 8) {
        bits -= 8;
        data[index++] = accumulator >> bits;
      }
    }
    if (index == bytes && (accumulator & ((1u << bits) - 1)) == 0)
      state = Available;
  }
};
