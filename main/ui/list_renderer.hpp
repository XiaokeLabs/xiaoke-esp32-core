#include "preview_elements.hpp"
#include "i18n_strings.h"
#pragma once
#include "board.h"
#include "button_names.hpp"
#include "columns.hpp"
#include "esp_timer.h"
#include "footer_marquee.hpp"
#include "heading.hpp"
#include "text_metrics.hpp"
#include "theme.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#if XIAOKE_CARD_ARTWORK
#include "../manifest/card_icon.hpp"
#else
struct CardIcon;
#endif


namespace base_ui {
inline Palette display_palette(const Board &board) {
  const bool mono = board.MonochromeDisplay();
  return palette(mono, mono && !board.AllowsTextAnimation());
}
// Input changes the selected content; unchanged visible text keeps its phase.
inline void reset_text_pages() {}
inline uint16_t line_background = palette(false).background;
// UI-label helper: callers must explicitly identify localized interface text.
// Dynamic app names, prose and statuses never use the compact lookup.
template <class Advance>
inline const char *fitting_label(const char *value, int width, Advance advance) {
  if (!value) return "";
  int full = 0;
  for (const char *p = value; *p;) full += advance(text_metrics::next(p));
  if (full <= width) return value;
  const char *shorter = i18n_compact(value);
  int compact = 0;
  for (const char *p = shorter; *p;) compact += advance(text_metrics::next(p));
  return compact < full ? shorter : value;
}
inline const char *fitting_label(const char *value, int width) {
  return fitting_label(value, width, text_metrics::advance);
}
inline void visible_text(char *out, size_t capacity, const Board &,
                         const char *value, int width, int scale = 1,
                         bool localized = false) {
  if (localized)
    value = fitting_label(value, width / scale);
  text_metrics::clip(out, capacity, value, width / scale);
}
inline void text_in(Board &board, int x, int y, int width, int height,
                    const char *value, uint16_t color, int scale = 1,
                    bool localized = false) {
  if (!value || !*value || scale < 1 || width <= 0 || height <= 0)
    return;
  if (scale > 1 && text_metrics::width(value) * scale > width)
    scale = 1;
  if (localized)
    value = fitting_label(value, width / scale);
  if (scale == 1 &&
      scrolling_line(board, x, y, width, height, value, color, line_background))
    return;
  char clipped[128]{};
  visible_text(clipped, sizeof(clipped), board, value, width, scale);
  const int glyph_height = text_metrics::height(clipped) * scale;
  if (glyph_height <= height)
    board.DisplayText(x, y + (height - glyph_height) / 2, clipped, color,
                      scale);
}
struct TextLine {
  const char *value;
  uint16_t color;
  int scale = 1;
};
struct InfoField {
  char label[96]{};
  char value[128]{};
  bool fit_value = false;
};
// N actual lines have N+1 gaps, including both box edges. Divide the remaining
// pixels between those gaps, with at most one pixel of rounding difference.
// The line's own box is exactly its visible glyph height, hence centered too.
template <size_t N>
bool text_group(Board &board, int x, int y, int width, int height,
                const TextLine (&lines)[N], uint16_t background = 0) {
  if (width <= 0 || height <= 0)
    return false;
  char visible[N][128]{};
  int heights[N]{}, count = 0, ink = 0;
  for (size_t i = 0; i < N; ++i) {
    if (!lines[i].value || !*lines[i].value || lines[i].scale < 1)
      continue;
    visible_text(visible[i], sizeof(visible[i]), board, lines[i].value, width,
                 lines[i].scale);
    if (!*visible[i])
      continue;
    heights[i] =
        text_metrics::height(board.AllowsTextAnimation() ? lines[i].value
                                                         : visible[i]) *
        lines[i].scale;
    ink += heights[i];
    ++count;
  }
  if (!count || ink > height)
    return false;
  int before = 0, ordinal = 0;
  for (size_t i = 0; i < N; ++i) {
    if (!heights[i])
      continue;
    const int top = before + (height - ink) * (++ordinal) / (count + 1);
    if (lines[i].scale != 1 ||
        !scrolling_line(board, x, y + top, width, heights[i], lines[i].value,
                        lines[i].color, background))
      board.DisplayText(x, y + top, visible[i], lines[i].color, lines[i].scale);
    before += heights[i];
  }
  return true;
}
inline void footer_in(Board &board, int x, int y, int width, int height,
                      const char *value, uint16_t color, uint16_t background) {
  line_background = background;
  footer_marquee.configure(board, x, y, width, height, value, color, background,
                           esp_timer_get_time());
  if (footer_marquee.active)
    footer_marquee.draw(board, esp_timer_get_time());
  else
    text_in(board, x, y, width, height, value, color);
}
struct Metrics {
  int header, footer, row, count;
};
struct Typography {
  int title, body, caption, gap, control;
};
constexpr Typography class_typography(ScreenClass size) {
  if (size == ScreenClass::Large) return {28, 20, 16, 8, 48};
  if (size == ScreenClass::Medium) return {22, 16, 14, 6, 40};
  return {18, 14, 12, 4, 32};
}
// Class defaults first, then fit the typography to the usable panel geometry.
// Keep the compact and wide formats usable even when the glass has an inset.
[[gnu::noinline]] inline Typography typography(int w, int h) {
  if (h <= 90 || w < 128) return {12, 12, 12, 2, 16};    // Short OLED/LED panels.
  if (w < 180 || h < 180) return {h >= 220 ? 16 : 12, 12, 12, 2, h < 180 ? 24 : 32};
  if (w >= 600 && h >= 700) return {32, 24, 20, 12, 56}; // Tall wide panels.
  if (w >= 600) return class_typography(ScreenClass::Large);
  if (w < 320) return class_typography(ScreenClass::Small);
  return class_typography(std::max(ScreenClass::Medium, screen_class(w, h)));
}
// Fit complete rows into the usable body without creating a partial card.
// The small remainder is moved into the footer so the card stack reaches the
// footer boundary exactly. A second row is admitted only when its compressed
// height remains readable; otherwise the reference row is retained.
inline void fit_rows(Metrics &m, int height, int target,
                     int minimum_row = 0) {
  const int body = std::max(1, height - m.header - m.footer);
  const int minimum = minimum_row > 0
                          ? minimum_row
                          : std::max(1, target);
  const int floor_count = std::max(1, body / std::max(1, target));
  const int candidate = std::max(1, (body + target - 1) / target);
  const int candidate_row = std::max(1, body / candidate);
  m.count = candidate_row >= minimum ? candidate : floor_count;
  m.row = std::max(1, body / m.count);
  m.footer += body - m.count * m.row;
}
struct Layout {
  int x, y, width, height;
  Metrics items;
  bool cards;
  int columns = 1;
  int radius = 0;
  int card_margin = 0;
  int row_gap = 0;
  int minimum_card_height = 0;
  bool reference_list = false;
  bool return_rail = false;
  bool round_inset = false;
  [[gnu::always_inline]] bool round() const {
#if !defined(XIAOKE_ROUND_LAYOUT) || XIAOKE_ROUND_LAYOUT
    return radius != 0;
#else
    return false;
#endif
  }
#if !defined(XIAOKE_ROUND_LAYOUT) || XIAOKE_ROUND_LAYOUT
  [[gnu::noinline]] Box span(int top, int lines) const {
    if (!round())
      return {x, top, width, lines};
    // Use the narrower chord at either end of the band. Everything in the
    // returned rectangle, including its touch targets, fits inside the glass.
    const int cy = y + height / 2;
    const int dy = std::max(cy - top, top + lines - cy);
    const int square = radius * radius - dy * dy;
    int low = 0, high = radius;
    while (low < high) {
      const int mid = (low + high + 1) / 2;
      if (mid * mid <= square)
        low = mid;
      else
        high = mid - 1;
    }
    return {x + width / 2 - low, top, 2 * low, lines};
  }
#else
  [[gnu::always_inline]] Box span(int top, int lines) const {
    return {x, top, width, lines};
  }
#endif
  int capacity() const { return columns * items.count; }
  Typography type() const {
    const int side = (radius + 3) * 14 / 10;
    // An inset reduces the safe chord, not the screen's typography tier
    // when the remaining width still fits medium controls and labels.
    if (round_inset && width >= 320 && height >= 220 && side < 280)
      return class_typography(ScreenClass::Medium);
    return round() ? typography(side, side) : typography(width, height);
  }
  int spacing() const { return type().gap; }
  Box row_band(int index) const {
    const int top = y + items.header;
    // Align every row to the safe width shared by the whole list.
    auto band = span(top, items.row * items.count);
    band.y = top + index * items.row;
    band.height = items.row;
    return band;
  }
  [[gnu::noinline]] Box cell(int index) const {
    const auto row = row_band(index / columns);
    const int gap = columns > 1 ? 2 * spacing() : 0;
    const int margin = reference_list ? card_margin : gap;
    const int available = row.width - 2 * margin - gap * (columns - 1);
    const int column = index % columns;
    if (reference_list) {
      const int width = available / columns;
      return {row.x + margin + column * (width + gap), row.y, width, items.row};
    }
    const int left = column * available / columns;
    const int right = (column + 1) * available / columns;
    return {row.x + gap * (column + 1) + left, row.y, right - left, items.row};
  }
  int card_height(int visible) const {
    const int height = items.row - row_gap;
    const bool compact_last_row = (width <= 72 && this->height <= 90) ||
        (return_rail && width == 320 && this->height == 240);
    return reference_list && compact_last_row && visible < capacity()
        ? std::min(height, minimum_card_height) : height;
  }
  Box card_box(int index, int visible) const {
    auto box = cell(index);
    box.height = card_height(visible);
    if (reference_list)
      box.y = y + items.header + (index / columns) * (box.height + row_gap);
    return box;
  }
  bool draws_cards(bool monochrome) const {
    return cards || (!monochrome && height >= 180);
  }
  Box item_box(int index, int visible, bool monochrome, bool pointer) const {
    const auto bounds = cell(index);
    if (reference_list)
      return height <= 40 ? Box{x, bounds.y, width, bounds.height} : card_box(index, visible);
    if (!draws_cards(monochrome))
      return {bounds.x + 1, bounds.y + 1, bounds.width - 4, bounds.height - 2};
    const int gap = spacing();
    const int inset = round() ? (columns == 1 ? 5 : 0) : columns == 1 ? 2 * gap : 0;
    const bool bottom_rail = pointer && !round() && width >= 208 && height >= 220;
    return {bounds.x + inset, bounds.y + 2, bounds.width - 2 * inset,
            bounds.height - (bottom_rail ? 2 * gap : 4)};
  }
  int row_at(int px, int py, int scroll, int total, bool monochrome, bool pointer) const {
    if (px < x || px >= x + width || py < y + items.header ||
        py >= y + items.header + items.count * items.row)
      return -1;
    const int visible = total - scroll;
    const int row = (py - y - items.header) / (card_height(visible) + row_gap);
    const int start = row * columns;
    for (int i = start; i < std::min(start + columns, capacity()) && scroll + i < total; ++i) {
      const auto box = item_box(i, visible, monochrome, pointer);
      if (box.contains(px, py))
        return scroll + i;
    }
    return -1;
  }
};
inline Metrics metrics(int height, bool touch = false) {
  Metrics m = height <= 40   ? Metrics{14, 0, height - 14, 1}
              : height <= 64 ? Metrics{14, 14, 28, 1}
              : height <= 80 ? Metrics{16, 16, height - 32, 1}
              : height < 120 ? Metrics{22, touch ? 36 : 24, touch ? 40 : 32, 1}
              : height < 180 ? Metrics{28, touch ? 44 : 24, touch ? 44 : 36, 1}
              : height < 220 ? Metrics{32, touch ? 48 : 28, 48, 1}
              : height < 280 ? Metrics{34, touch ? 48 : 28, 54, 1}
              : height < 400 ? Metrics{36, touch ? 52 : 30, 62, 1}
              : height < 600 ? Metrics{42, touch ? 56 : 34, 72, 1}
                             : Metrics{50, touch ? 60 : 36, 84, 1};
  // The row is a visual target, not a fixed pagination slot.  Fit complete
  // rows into the actual body and absorb the integer remainder into the footer
  // so a page with enough cards never leaves a partial card-sized gap.
  const int minimum = m.row >= 60 ? 56
                    : m.row >= 54 ? 48
                                  : std::max(24, m.row * 2 / 3);
  fit_rows(m, height, m.row, minimum);
  return m;
}
inline int heading_size(const Layout &l, bool mono) {
  const auto type = l.type();
  const int title = mono && type.title == 18 ? 16 : type.title;
  return title > 12 ? std::max(0, std::min(title, l.items.header - 8)) : 0;
}
inline int styled_width(const char *value, int size) {
  if (size <= 0 || size == 12) return text_metrics::width(value);
  int width = 0;
  for (const char *p = value; p && *p;)
    width += heading_font::advance(text_metrics::next(p), size);
  return width;
}
inline int styled_height(int size) {
  return size > 0 && size != 12 ? heading_font::height(size) : 12;
}
inline int label_box_width(const char *label, int size, int preferred, int limit) {
  preferred = std::clamp(preferred, 0, std::max(0, limit));
  const int full = styled_width(label, size);
  if (full <= limit)
    return std::max(preferred, full);
  const int compact = styled_width(i18n_compact(label), size);
  return compact <= limit ? std::max(preferred, compact) : preferred;
}
inline int list_heading_height(int height, int title, int gap) {
  return height <= 90 ? 16 : title + std::max(2 * gap, title > 12 ? 6 : 0);
}
struct ControlLabelFit {
  const char *text;
  int pixels;
  bool fits;
};
inline ControlLabelFit control_label_fit(Box box, const char *text, int size, int preferred_inset,
                                         int minimum_inset) {
  const int width = label_box_width(text, size, box.width - 2 * preferred_inset,
                                    box.width - 2 * minimum_inset);
  const auto *label = fitting_label(text, width, [size](uint32_t cp) {
    return size == 12 ? text_metrics::advance(cp) : heading_font::advance(cp, size);
  });
  const int pixels = styled_width(label, size);
  return {label, std::min(pixels, width), pixels > 0 && pixels <= width && styled_height(size) <= box.height};
}
inline int state_ring_size(Typography type) {
  return type.control == 56 ? 104 : 2 * type.control - 16;
}
[[gnu::noinline]] inline void heading_in(Board &board, int x, int y, int width, int height,
                       const char *value, uint16_t color, uint16_t background,
                       int size, bool localized = false) {
  if (!size || heading_font::height(size) > height) {
    text_in(board, x, y, width, height, value, color, 1, localized);
    return;
  }
  int measured = 0;
  for (const char *p = value; p && *p;) measured += heading_font::advance(text_metrics::next(p), size);
  if (measured > width) {
    const char *shorter = localized
        ? fitting_label(value, width, [size](uint32_t cp) { return heading_font::advance(cp, size); })
        : value;
    int short_width = 0;
    for (const char *p = shorter; *p;) short_width += heading_font::advance(text_metrics::next(p), size);
    if (short_width <= width) value = shorter;
    else {
      // Preserve the action's meaning before trading it for an ellipsis.
      text_in(board, x, y, width, height, value, color, 1, localized);
      return;
    }
  }
  board.DisplayHeading(x, y + (height - heading_font::height(size)) / 2,
                       value, color, background, size);
}
[[gnu::noinline]] inline void centered_value(Board &b, Box box, const char *value,
                                             int size, uint16_t ink, bool smooth = false) {
  if (!value || !*value) return;
  if (styled_height(size) > box.height || styled_width(value, size) > box.width)
    size = 12;
  const int width = std::min(box.width, styled_width(value, size));
  heading_in(b, box.x + (box.width - width) / 2, box.y, width, box.height,
             value, ink, smooth ? line_background : ink, size > 12 ? size : 0);
}
inline Layout layout(int w, int h, bool round, bool pointer,
                     int safe_inset = 0) {
  int x = 0, y = 0;
#if !defined(XIAOKE_ROUND_LAYOUT) || XIAOKE_ROUND_LAYOUT
  if (round) {
    const int diameter = std::min(w, h);
    const int radius = std::max(1, diameter / 2 - std::max(3, safe_inset));
    const int vertical = std::max(0, radius - diameter * 9 / 100);
    x = w / 2 - radius;
    y = h / 2 - vertical;
    w = 2 * radius;
    h = 2 * vertical;
    if (h >= 80) {
      auto items = metrics(h, pointer);
      if (diameter <= 240)
        fit_rows(items, h, 44, 32);
      Layout result{x, y, w, h, items, diameter >= 220, 1, radius};
      result.round_inset = safe_inset > 3;
      if (result.round_inset) {
        const auto type = result.type();
        const auto band = result.span(y + items.header, items.row * items.count);
        const int minimum_card = type.control + 4 * type.body + 2 * type.gap;
        if (band.width >= 2 * minimum_card + 6 * type.gap)
          result.columns = 2;
      }
      return result;
    }
    // The fallback below is the rectangular layout for very small displays.
    w = h = diameter;
    x = y = 0;
  }
#endif
  if (round) {
    const int side = std::min(w, h) * 7 / 10;
    x = (w - side) / 2;
    y = (h - side) / 2;
    w = h = side;
  } else {
    const int inset = std::clamp(safe_inset, 0, (std::min(w, h) - 1) / 2);
    x = y = inset;
    w -= 2 * inset;
    h -= 2 * inset;
  }
  Metrics items = metrics(h, pointer);
  if (w < 200 && items.row > 62) {
    items.row = 62;
    fit_rows(items, h, items.row, items.row >= 60 ? 56 : 48);
  }
  const bool cards = h >= 180 && w >= 180;
  const auto type = typography(w, h);
  const int icon = w < 360 ? std::min(32, type.control) : type.control;
  const int gap = 2 * type.gap;
  const int minimum = icon + 5 * type.body + 3 * type.gap;
  const int columns = cards ? std::max(1, (w - gap) / (minimum + gap)) : 1;
  if (!round && cards && pointer && w >= 208 && h >= 220) {
    items.header = type.title + 3 * type.gap - 2;
    items.footer = type.control + 3 * type.gap;
    const int row = icon + 2 * gap;
    items.count = std::max(1, (h - items.header - items.footer + type.gap) / row);
    items.row = row;
    items.footer = h - items.header - items.count * items.row;
  }
  return {x, y, w, h, items, cards, columns};
}
inline Layout layout(const Board &board) {
  Layout result =
      layout(board.DisplayWidth(), board.DisplayHeight(), board.RoundDisplay(),
             board.HasPointer(), board.DisplaySafeInset());
  if (!board.AllowsTextAnimation() && !board.HasPointer()) {
    const int lines = int(text_metrics::page_count(
        navigation_hint(board, true, true), result.width - 8));
    const int maximum = result.height - result.items.header - result.items.row;
    result.items.footer = std::min(
        maximum, std::max(result.items.footer, 16 + std::max(1, lines) * 14));
    const int minimum = result.items.row >= 60
                            ? 56
                            : result.items.row >= 54
                                ? 48
                                : std::max(24, result.items.row * 2 / 3);
    fit_rows(result.items, result.height, result.items.row, minimum);
  }
  if (board.MonochromeDisplay())
    result.columns = result.width >= 400 ? std::max(1, result.width / 192) : 1;
  return result;
}
inline bool touch_toolbar(const Layout &l) {
  if (l.round())
    return l.radius >= 128;
  return l.width >= 180 && l.height >= 150;
}
inline bool list_footer(const Layout &l) {
  return !l.round() && l.width >= 208 && l.height >= 220;
}
inline int list_caption(const Layout &l, const Board &board) {
#if CONFIG_ESPTOOLPY_FLASHSIZE_4MB
  (void)l;
  (void)board;
  return 12;
#else
  return board.MonochromeDisplay() && !board.AllowsTextAnimation() && l.width < 320 ? 12 : l.type().caption;
#endif
}
inline int notice_height(const Layout &l, const Board &board, const char *notice, int width) {
  const int caption = styled_height(list_caption(l, board));
  if (board.AllowsTextAnimation() || !notice)
    return caption;
  const auto *label = fitting_label(notice, width);
  return std::max(caption, std::min(3, int(text_metrics::page_count(label, width))) * 12);
}
[[gnu::noinline]] inline Layout catalog_layout(Layout l, const Board &board, bool navigation,
                                             const char *notice, bool root_view = false,
                                             bool touch_voice = false) {
  if (l.round()) {
    if (l.width < 200)
      fit_rows(l.items, l.height, 30, 24);
    const int reserve = board.HasPointer() && !touch_voice ? l.spacing() : l.items.footer;
    if (notice)
      l.items.header += notice_height(l, board, notice, l.width) + l.spacing();
    // Notices and controls change the number of complete rows rather than
    // stretching a smaller number of cards to fill the available height.
    const int body = std::max(1, l.height - l.items.header - reserve);
    l.items.row = std::min(l.items.row, body);
    l.items.count = std::max(1, body / l.items.row);
    l.items.footer = l.height - l.items.header - l.items.count * l.items.row;
    return l;
  }
  if (l.height <= 40) {
    if (!navigation) {
      l.reference_list = true;
      l.card_margin = 2;
      l.items = {16, 0, l.height - 16, 1};
    }
    return l;
  }
  l.x = board.DisplaySafeInset();
  l.width = board.DisplayWidth() - 2 * l.x;
  const auto t = l.type();
  const bool touch = board.HasPointer(), mono = board.MonochromeDisplay();
  const bool short_screen = l.height <= 90;
  const int gap = t.gap * 2;
  const int margin = l.width < 180 || l.height < 180 ? t.gap : gap;
  const int icon = !navigation && l.height >= 160 && l.width - 2 * margin >= 140
      ? l.width < 360 ? 32 : std::max(32, t.control) : 0;
  const bool static_display = !board.AllowsTextAnimation();
  const bool static_short = static_display && l.height < 160;
  int minimum_width = static_short ? 160
      : (icon ? icon + t.gap : 0) + t.body * (navigation ? 4 : 5) + 2 * t.gap;
  if (static_display && navigation && !static_short)
    for (int i = 0; i < int(terminal::Column::Count); ++i) {
      const auto *label = i18n_text(terminal::column_title(terminal::Column(i)));
      minimum_width = std::max(minimum_width, styled_width(label, t.body) + 2 * t.gap);
    }
  l.columns = std::max(1, (l.width - 2 * margin + gap) / (minimum_width + gap));
  l.card_margin = margin;
  l.reference_list = true;
  l.return_rail = navigation && !touch;
  l.cards = true;
  l.row_gap = l.height < 180 ? t.gap : gap;
  const int control = touch ? (touch_voice ? t.control : 0) : navigation ? t.control
                    : show_column_key_hint(board, root_view) ? styled_height(t.caption) : 0;
  const int header = list_heading_height(l.height, mono && t.title == 18 ? 16 : t.title, t.gap);
  const int base_top = header + t.gap;
  const int status_height = notice && !short_screen
      ? notice_height(l, board, notice, l.width - 2 * margin) : 0;
  const bool single_line_status = l.width >= 240 &&
      status_height == styled_height(list_caption(l, board));
  // The reference reserves one caption and a gap. The native line box
  // already contains spare height, including room for taller glyphs.
  const int status_gap = single_line_status ? std::max(0, t.gap + t.caption - status_height) : t.gap;
  const int top = base_top + (status_height ? status_height + status_gap : 0);
  const int bottom = std::max(top + 12, l.height - (control ? control + 3 * t.gap : t.gap));
  const int minimum = static_short && root_view ? 28
      : std::max(icon, t.body + (!navigation && l.height >= 160 ? t.caption + t.gap : 0)) + 2 * t.gap;
  l.minimum_card_height = minimum;
  const int regular_control = touch && l.width >= 208 && l.height >= 220 ? t.control : control;
  const int regular_body = l.width < 180 || l.height < 180 ? bottom - top
      : std::max(12, l.height - base_top - (regular_control ? regular_control + 3 * t.gap : t.gap));
  const int regular_count = std::max(1, (regular_body + l.row_gap) / (minimum + l.row_gap));
  // Retain the agreed short-display rows, square e-paper cards, and 240x240
  // touch targets. The 320x240 physical column picker uses its full-height grid.
  const bool approved_taller_cards = navigation ? !touch && l.width == 320 && l.height == 240
      : (l.height == 64 && l.width <= 128) || (touch && l.width == 240 && l.height == 240) ||
        (mono && static_display && l.width == 200 && l.height == 200);
  const int card_limit = approved_taller_cards ? minimum + t.gap : minimum;
  const int height = std::min(card_limit, (regular_body + l.row_gap) / regular_count - l.row_gap);
  const int stride = std::max(1, std::min(height + l.row_gap, l.height - top));
  const int count = std::max(1, std::min((bottom - top + l.row_gap) / stride,
                                          (l.height - top) / stride));
  l.items = {top, l.height - top - count * stride, stride, count};
  return l;
}
inline Box compact_footer_slot(const Layout &l, int index) {
  const int top = l.y + l.height - l.items.footer + 16;
  const int height = l.items.footer - (l.round() ? 26 : 16);
  const auto band = l.span(top, height);
  if (l.round()) {
    const int center = band.width * 2 / 5;
    const int side = (band.width - center) / 2;
    return {index == 0 ? band.x : index == 1 ? l.x + (l.width - center) / 2
                                            : band.x + band.width - side,
            band.y, index == 1 ? center : side, band.height};
  }
  const int left = band.width * index / 3, right = band.width * (index + 1) / 3;
  return {band.x + left, band.y, right - left, height};
}
inline void wrapped_in(Board &board, int x, int y, int width, int height,
                       const char *value, uint16_t color, bool centered = false) {
  const int count = int(text_metrics::page_count(value, width));
  int ink = 0;
  for (int i = 0; i < count; ++i) {
    char line[128]{};
    text_metrics::page(line, sizeof(line), value, width, i);
    ink += text_metrics::height(line);
  }
  if (!count || ink > height) {
    text_in(board, x, y, width, height, value, color);
    return;
  }
  int before = 0;
  for (int i = 0; i < count; ++i) {
    char line[128]{};
    text_metrics::page(line, sizeof(line), value, width, i);
    const int top = before + (height - ink) * (i + 1) / (count + 1);
    const int offset = centered ? (width - text_metrics::width(line)) / 2 : 0;
    board.DisplayText(x + offset, y + top, line, color, 1);
    before += text_metrics::height(line);
  }
}
inline Box column_key_hint_box(const Board &board, const Layout &l, int caption) {
  const int gap = l.spacing();
  const int inset = l.round() ? std::max(2 * gap, l.items.footer / 2) : 2 * gap;
  const char *label = column_key_hint(board);
  int height = styled_height(caption);
  if (!board.AllowsTextAnimation() && !l.round() && text_metrics::width(label) > l.width - 4 * gap)
    height += gap;
  const auto band = l.span(l.y + l.height - inset - height, height);
  return {band.x + 2 * gap, band.y, band.width - 4 * gap, band.height};
}
inline void draw_column_key_hint(Board &board, const Layout &l, const Palette &colors, int caption) {
  const char *label = column_key_hint(board);
  const auto box = column_key_hint_box(board, l, caption);
  preview_element("column-key-hint", box.x, box.y, box.width, box.height, label, caption);
  if (styled_width(label, caption) <= box.width)
    heading_in(board, box.x, box.y, box.width, box.height, label, colors.muted,
               colors.muted, caption > 12 ? caption : 0);
  else if (board.AllowsTextAnimation())
    footer_in(board, box.x, box.y, box.width, box.height, label, colors.muted, colors.background);
  else
    wrapped_in(board, box.x, box.y, box.width, box.height, label, colors.muted);
}
inline void surface(Board &board, Box box, uint16_t color, uint16_t background,
                    int radius, bool raised = false) {
  if (board.MonochromeDisplay() || radius == 0) {
    board.DisplayRect(box.x, box.y, box.width, box.height, color);
    return;
  }
  if (raised && background == palette(false).background && background != 0) {
    const auto edge = palette(false).line;
    const int shoulder = std::max(2, radius / 2);
    board.DisplayRect(box.x + shoulder, box.y + box.height - 1,
                      box.width - 2 * shoulder, 2, edge);
    board.DisplayRect(box.x + radius, box.y + box.height + 1,
                      box.width - 2 * radius, 1, edge);
  }
  board.DisplayRoundedRect(box.x, box.y, box.width, box.height, radius, color, background);
  if (raised && background == 0 && box.width > 2 * radius + 4)
    board.DisplayRect(box.x + radius + 2, box.y, box.width - 2 * radius - 4, 1,
                      palette(false).line);
}
[[gnu::noinline]] inline void draw_app_icon(Board &b, Box box, const CardIcon *art) {
  const auto c = palette(false);
  preview_element("icon", box.x, box.y, box.width, box.height);
#if XIAOKE_CARD_ARTWORK
  if (art && art->state == CardIcon::Available &&
      b.DisplayAppThumbnail(box.x, box.y, box.width, *art)) return;
#else
  (void)art;
#endif
  // All tiles share the same two edge inks in the 16-color framebuffer.
  surface(b, box, c.primary, c.background, box.width / 4);
  const int unit = box.width / 8;
  const int x = box.x + box.width / 2, y = box.y + box.height / 2;
  const auto rect = [&](int left, int top, int width, int height) {
    b.DisplayRect(x + left * unit / 2, y + top * unit / 2,
                  width * unit / 2, height * unit / 2, c.on_primary);
  };
  rect(-3, -3, 2, 2); rect(1, -3, 2, 2);
  rect(-3, 1, 2, 2); rect(1, 1, 2, 2);
}
inline int touch_menu_width(const Layout &l, const char *text = nullptr) {
  const int label = styled_width(text ? text : i18n_text("MENU"), l.type().caption) + 10;
  return std::min(l.width / 2, std::max(l.width >= 400 ? 80 : 34, label));
}
inline Box touch_menu_box(const Layout &l, const char *text = nullptr) {
  const auto band = l.span(l.y, l.items.header);
  const int width = touch_menu_width(l, text);
  const int height = l.reference_list ? (l.height <= 90 ? 16 : l.type().title + 2 * l.spacing())
                                      : l.items.header - 3;
  return {band.x + band.width - width, l.y, width, height};
}
inline Box touch_back_box(const Layout &l, bool browse = false) {
  const int height = browse ? std::min(l.items.header, l.height <= 90 ? 16 : l.type().title + 2 * l.spacing())
                            : l.items.header;
  return {l.span(l.y, l.items.header).x, l.y,
          browse || touch_toolbar(l) ? height : 0, height - 3};
}
inline Box touch_voice_box(const Layout &l) {
  if (!touch_toolbar(l))
    return compact_footer_slot(l, 1);
  const int height = l.items.footer - 18;
  const auto band = l.span(l.y + l.height - height - 2, height);
  const int width = std::min(band.width, l.width / 3);
  return {band.x + (band.width - width) / 2, band.y, width, height};
}
inline Box touch_list_voice_box(const Layout &l) {
  const auto type = l.type();
  const int y = l.y + l.height - type.control - type.gap;
  const auto band = l.span(y, type.control);
  const int label_width = std::max(styled_width(i18n_text("Voice apps"), type.caption),
                                   styled_width(i18n_text("End voice"), type.caption));
  const int width = std::min(std::max(160, label_width + 2 * type.gap), band.width - 2 * type.gap);
  return {band.x + (band.width - width) / 2, y, width, band.height};
}
inline void draw_back_chevron(Board &board, Box box) {
  const auto colors = display_palette(board);
  preview_element("header-back", box.x, box.y, box.width, box.height, i18n_text("BACK"));
  const int x = box.x + box.width / 2, y = box.y + box.height / 2;
  for (int dy = -5; dy <= 5; ++dy)
    board.DisplayRect(x - 3 + std::abs(dy), y + dy, 2, 1, colors.accent);
}
inline void draw_view_switch(Board &board, Box box, const char *label, int size) {
  const auto colors = display_palette(board);
  preview_element(has_column_picker(board) ? "column-menu" : "direct-link",
                  box.x, box.y, box.width, box.height, label);
  const int available = label_box_width(label, size, box.width - 4, box.width - 1);
  const int width = std::min(available, styled_width(label, size));
  const int inset = std::min(4, box.width - width);
  line_background = colors.background;
  heading_in(board, box.x + box.width - width - inset, box.y, width, box.height, label,
             colors.accent, colors.accent, size > 12 ? size : 0, true);
}
inline void touch_button(Board &board, int x, int y, int width, int height,
                         const char *label, int size = 12) {
  const bool mono = board.MonochromeDisplay();
  const auto colors = display_palette(board);
  const bool flat = board.DisplayHeight() <= 90;
  const uint16_t background = mono ? colors.primary : flat ? colors.background : colors.secondary;
  const Box box{x, y, width, height};
  auto fit = control_label_fit(box, label, size, 4, flat ? 0 : 1);
  if (!fit.fits) {
    size = 12;
    fit = control_label_fit(box, label, size, 4, flat ? 0 : 1);
    for (int compact = 11; compact >= 8 && !fit.fits; --compact) {
      auto candidate = control_label_fit(box, label, compact, 1, flat ? 0 : 1);
      if (candidate.fits) {
        fit = candidate;
        size = compact;
      }
    }
  }
  preview_element("control", x, y, width, height, label, size, background);
  surface(board, box, background, colors.background, flat ? 0 : height / 2);
  line_background = background;
  const uint16_t ink = mono ? colors.on_primary : colors.text;
  heading_in(board, x + (width - fit.pixels) / 2, y, fit.pixels, height,
             fit.text, ink, size > 12 ? ink : background, size == 12 ? 0 : size);
}
inline void draw_touch_footer(Board &board, const Layout &l, bool voice, int caption) {
  if (!voice)
    return;
  const auto box = touch_voice_box(l);
  touch_button(board, box.x, box.y, box.width, box.height, i18n_text("HOLD MIC"), caption);
}
struct Row {
  char title[96]{};
  char subtitle[128]{};
  const CardIcon *art = nullptr;
  bool app = false;
  bool selected = false;
  // Read-only rows use a quiet information layout instead of a tappable card.
  bool interactive = true;
  bool localized_title = false;
  bool placeholder = false;
#ifdef XIAOKE_PREVIEW_ELEMENTS
  const char *preview_role = nullptr;
#endif
};

struct FieldCopy {
  Box box;
  int label_height;
  int value_height;
};

inline int field_line_height(const char *value, int width, int size) {
  if (styled_width(value, size) <= width)
    return styled_height(size);
  if (width <= 0 || VerticalReader::line_count(value, width, size) != 2)
    return 0;
  return styled_height(size) + VerticalReader::line_height(size);
}

inline FieldCopy info_row_copy(Box cell, int screen_height, const Row &row, Typography type) {
  const int padding = screen_height <= 90 ? 5 : 14;
  const int limit = cell.width - padding - 1;
  Box copy{cell.x + padding, cell.y + 2, cell.width - 2 * padding, cell.height - 4};
  copy.width = std::min(limit, std::max({copy.width, styled_width(row.title, type.body),
                                        styled_width(row.subtitle, type.caption)}));
  return {copy, field_line_height(row.title, copy.width, type.body),
          field_line_height(row.subtitle, copy.width, type.caption)};
}

inline bool field_copy_fits(const FieldCopy &field) {
  return field.label_height && field.value_height &&
         field.label_height + field.value_height <= field.box.height;
}

inline void draw_field_lines(Board &b, Box box, const char *value, int size, uint16_t ink) {
  const int glyph = styled_height(size);
  for (int y = box.y; *value && y + glyph <= box.y + box.height; y += VerticalReader::line_height(size)) {
    const auto *end = VerticalReader::line_end(value, box.width, size);
    if (end == value)
      break;
    char line[128]{};
    memcpy(line, value, size_t(end - value));
    heading_in(b, box.x, y, box.width, glyph, line, ink, ink, size > 12 ? size : 0);
    value = end;
  }
}

inline int card_title_width(Box card, int gap, const char *title, int size) {
  return label_box_width(title, size, card.width - 2 * gap, card.width - gap - 1);
}

// Keep a consistent type size for app names. Long names use an ellipsis.
[[gnu::noinline]] inline bool app_text_group(Board &b, int x, int y, int width, int height,
                           const Row &row, uint16_t title_color,
                           uint16_t description_color, bool compact,
                           int title_size, uint16_t background, int caption = 12) {
#if !CONFIG_ESPTOOLPY_FLASHSIZE_4MB
  const int styled_block = title_size + (*row.subtitle ? 2 * caption - 8 : 0);
  if (caption > 12 && title_size > 12 && styled_block <= height && heading_font::height(title_size) <= height) {
    const int gap = caption - 8;
    const int block = title_size + (*row.subtitle ? caption + gap : 0);
    const int top = y + (height - block) / 2;
    const auto draw = [&](const char *value, int y, int size, uint16_t ink) {
      char clipped[128];
      text_metrics::clip(clipped, sizeof(clipped), value, width,
                         [size](uint32_t cp) { return heading_font::advance(cp, size); });
      b.DisplayHeading(x, y - 3, clipped, ink, background, size);
    };
    if (row.localized_title)
      heading_in(b, x, top - 3, width, heading_font::height(title_size), row.title,
                 title_color, background, title_size, true);
    else
      draw(row.title, top, title_size, title_color);
    if (*row.subtitle) {
      // One blend per caption color keeps the same inks over all cards.
      const int baseline = top + title_size + gap;
      char clipped[128];
      text_metrics::clip(clipped, sizeof(clipped), row.subtitle, width,
                         [caption](uint32_t cp) { return heading_font::advance(cp, caption); });
      b.DisplayHeading(x, baseline - 3, clipped, description_color, background, caption);
    }
    return true;
  }
#else
  (void)caption;
#endif
  char description[3][128]{};
  const int maximum = compact ? 0 : height >= 80 ? 3 : height >= 56 ? 2 : 1;
  int count = 0;
  const char *remaining = row.subtitle;
  for (int i = 0; i < maximum && *remaining; ++i) {
    // All card previews are static; the full summary has its own reader.
    const bool last = i + 1 == maximum;
    const char *end =
        last ? remaining + strlen(remaining)
             : text_metrics::page_end(remaining, width, sizeof(description[i]));
    const auto length =
        std::min<size_t>(end - remaining, sizeof(description[i]) - 1);
    memcpy(description[i], remaining, length);
    text_metrics::trim_invalid_tail(description[i]);
    if (last) {
      char clipped[128];
      text_metrics::clip(clipped, sizeof(clipped), description[i], width);
      strcpy(description[i], clipped);
    }
    remaining = end;
    ++count;
  }
  constexpr int description_line = 12;
  const int description_height = count ? count * 14 - 2 : 0;
  char visible_title[128]{};
  const char *body_title = row.localized_title ? fitting_label(row.title, width)
                                              : row.title;
  const int required_title = heading_font::height(title_size);
  if (title_size && required_title + description_height + (count ? 4 : 0) > height)
    title_size = height >= 22 + description_height + 4 ? 16 : 0;
  if (row.localized_title && title_size) {
    const auto advance = [title_size](uint32_t cp) { return heading_font::advance(cp, title_size); };
    if (styled_width(fitting_label(row.title, width, advance), title_size) > width)
      title_size = 0;
  }
  if (title_size) {
    const auto advance = [title_size](uint32_t cp) { return heading_font::advance(cp, title_size); };
    text_metrics::clip(visible_title, sizeof(visible_title),
                       row.localized_title ? fitting_label(row.title, width, advance) : row.title,
                       width, advance);
  } else
    text_metrics::clip(visible_title, sizeof(visible_title), body_title, width);
  const int title_height = title_size ? std::min(height, heading_font::height(title_size))
                                     : text_metrics::height(visible_title);
  if (title_height + description_height > height)
    return false;
  const int spare = height - title_height - description_height;
  const int inner = count ? std::min(spare, 3) : 0;
  const int outer = (spare - inner) / 2;
  if (title_size)
    b.DisplayHeading(x, y + outer + (title_height - heading_font::height(title_size)) / 2,
                     visible_title, title_color, background, title_size);
  else if (!row.localized_title ||
           !scrolling_line(b, x, y + outer, width, title_height, body_title, title_color, background))
    b.DisplayText(x, y + outer, visible_title, title_color, 1);
  int top = y + outer + title_height + inner;
  for (int i = 0; i < count; ++i) {
    b.DisplayText(x, top + (description_line - text_metrics::height(description[i])) / 2,
                  description[i], description_color, 1);
    top += description_line + 2;
  }
  return true;
}

// 商店、详情、安装确认、设置和错误恢复使用同一布局和命中区域。
// 横屏显示完整卡片，窄屏增加文字区域，OLED 保持高对比；所有列表都可滚动。
[[gnu::noinline]] inline void content_status(Board &b, Box area, const char *label,
                                           bool loading, const Palette &colors,
                                           Typography type) {
  const int diameter = state_ring_size(type);
  const char *copy = label;
  int body = 12;
  int lines = 0;
  for (const int size : {type.body, type.caption}) {
    const auto advance = [size](uint32_t cp) {
      return size > 12 ? heading_font::advance(cp, size) : text_metrics::advance(cp);
    };
    const auto *fit = fitting_label(label, area.width, advance);
    const int count = VerticalReader::line_count(fit, area.width, size);
    if (count && styled_height(size) + (count - 1) * VerticalReader::line_height(size) <= area.height &&
        (!lines || count < lines)) {
      body = size;
      lines = count;
      copy = fit;
      if (lines == 1)
        break;
    }
  }
  const int line = styled_height(body);
  const int line_step = VerticalReader::line_height(body);
  const int copy_height = line + std::max(0, lines - 1) * line_step;
  const int gap = 2 * type.gap;
  const bool spinner = loading && !b.MonochromeDisplay() &&
      b.AllowsTextAnimation() && area.width >= diameter && area.height >= diameter + gap + copy_height;
  const int group_height = copy_height + (spinner ? diameter + gap : 0);
  int top = area.y + std::max(0, (area.height - group_height) / 2);
  line_background = colors.background;
  if (spinner) {
    activity = {area.x + (area.width - diameter) / 2, top, -1,
                colors.accent, colors.background, true, colors.line, diameter};
    activity.draw(b, esp_timer_get_time());
    top += diameter + gap;
  }
  preview_element("placeholder", area.x, area.y, area.width, area.height, copy, body);
  const auto ink = loading ? colors.muted : colors.text;
  if (!lines && !b.AllowsTextAnimation() && text_metrics::width(label) > area.width) {
    const int height = std::min(area.height, int(text_metrics::page_count(label, area.width)) * 14);
    wrapped_in(b, area.x, area.y + (area.height - height) / 2, area.width, height,
               fitting_label(label, area.width), ink, true);
    return;
  }
  if (lines > 1) {
    for (int row = 0; row < lines; ++row) {
      const auto *end = VerticalReader::line_end(copy, area.width, body);
      char buffer[128]{};
      memcpy(buffer, copy, size_t(end - copy));
      centered_value(b, {area.x, top + row * line_step, area.width, line}, buffer, body, ink);
      copy = end;
    }
    return;
  }
  centered_value(b, {area.x, top, area.width, line},
                 lines ? copy : fitting_label(label, area.width), body, ink);
}
template <class GetRow>
void render(Board &b, const char *heading, const char *status, int selected,
            int total, int scroll, GetRow get_row, bool voice = false,
            int app_total = -1, bool root_view = false,
            int app_position = -1, bool localized_heading = true,
            const char *view_switch = nullptr, bool loading = false,
            const char *header_status = nullptr, const Layout *catalog = nullptr,
            int batch_size = 0, int app_rows = -1, bool voice_active = false,
            bool column_picker = false) {
  const Layout l = catalog ? *catalog : layout(b);
  const int y0 = l.y, h = l.height;
  const bool mono = b.MonochromeDisplay(), compact = h <= 40,
             touch = b.HasPointer();
  const bool two_line = compact && l.reference_list;
  const auto colors = display_palette(b);
  const uint16_t bg = colors.background, fg = colors.text,
                 muted = colors.muted, accent = colors.accent;
  const Metrics m = l.items;
  auto type = l.type();
  type.caption = list_caption(l, b);
  Row only_row;
  if (total == 1) {
    get_row(0, &only_row);
    if (touch && view_switch && only_row.placeholder)
      type.caption = l.type().caption;
  }
  const int footer_y = y0 + h - m.footer;
  const auto footer = l.span(footer_y, m.footer);
  const auto mic = touch_list_voice_box(l);
  const auto status_box = [&](int caption, int row_count) {
    const int height = styled_height(caption);
    const int edge = voice ? mic.y : y0 + h;
    const int occupied = std::clamp(row_count - scroll, 0, l.capacity());
    const int last_row = y0 + m.header + (occupied + l.columns - 1) / l.columns * m.row;
    const int top = std::max(std::min(footer_y, edge - height), last_row);
    return l.span(top, std::max(0, std::min(height, edge - top)));
  };
  const bool column_hint = show_column_key_hint(b, root_view);
  const bool key_footer = !touch && !l.reference_list && h > 80 && !column_hint;
  const char *hint = navigation_hint(b, voice, root_view);
  const bool styled_footer = key_footer && (!status || !*status) &&
      styled_height(type.caption) < m.footer && styled_width(hint, type.caption) <= footer.width - 8;
  if ((key_footer && !styled_footer) ||
      (column_hint && styled_width(column_key_hint(b), type.caption) >
                          column_key_hint_box(b, l, type.caption).width) ||
      (header_status && styled_width(header_status, type.caption) >
                            l.span(y0, m.header).width - 4 * type.gap))
    type.caption = 12;
  const int cards_count = total - l.return_rail;
  if (type.caption > 12 && status && *status && (touch || (l.reference_list && !column_hint && !l.return_rail))) {
    const auto band = touch ? status_box(type.caption, cards_count) : footer;
    const int inset = touch ? 6 : 4;
    if (band.height >= 12 && (band.height < styled_height(type.caption) ||
                             styled_width(status, type.caption) > band.width - inset))
      type.caption = 12;
  }
  int column_size = type.body;
  for (int i = 0; (type.caption > 12 || (column_picker && column_size > 12)) &&
                  i < l.capacity() && scroll + i < cards_count; ++i) {
    Row row;
    if (total == 1)
      row = only_row;
    else
      get_row(scroll + i, &row);
    if (!row.interactive && !row.placeholder && *row.subtitle && type.caption > 12) {
      const auto cell = l.reference_list ? l.card_box(i, cards_count - scroll) : l.cell(i);
      if (!field_copy_fits(info_row_copy(cell, h, row, type)))
        type.caption = 12;
    }
    if (!column_picker && row.interactive && row.localized_title && !row.app && !*row.subtitle &&
        l.draws_cards(mono) && type.caption > 12) {
      const auto card = l.item_box(i, cards_count - scroll, mono, touch);
      const int width = card_title_width(card, type.gap, row.title, type.body);
      const auto *label = fitting_label(row.title, width, [size = type.body](uint32_t cp) {
        return heading_font::advance(cp, size);
      });
      const int height = field_line_height(label, width, type.body);
      if (!height || height > card.height)
        type.caption = 12;
    }
    if (column_picker && row.interactive && row.localized_title) {
      Box label = l.item_box(i, cards_count - scroll, mono, touch);
      if (l.draws_cards(mono)) {
        label.width -= type.gap;
        label.x += type.gap;
      } else {
        label.width -= 12;
        label.height -= 2;
      }
      if (!control_label_fit(label, row.title, column_size, type.gap / 2, 1).fits)
        column_size = 12;
    }
  }
  const int title_size = l.reference_list
      ? (mono && type.title == 18 ? 16 : type.title)
      : heading_size(l, mono);
  begin_text_frame();
  line_background = bg;
  b.DisplayClear(bg);
  char page[24]{};
  if (l.reference_list) {
    const int capacity = l.capacity();
    const auto viewports = [capacity](int items) { return (items + capacity - 1) / capacity; };
    int position = scroll / capacity + 1;
    int pages = viewports(app_rows < 0 ? cards_count : app_rows);
    if (batch_size > 0 && app_total > 0 && app_position > 0) {
      const int per_batch = viewports(batch_size);
      position += (app_position - 1) / batch_size * per_batch;
      pages = std::max(app_total / batch_size * per_batch + viewports(app_total % batch_size),
                       position + pages - scroll / capacity - 1);
    }
    if (pages > 1 && (app_rows < 0 || app_position > 0))
      snprintf(page, sizeof(page), "%d/%d", position, pages);
  } else if (!l.reference_list && app_total > 0) {
    const int position = app_position < 0 ? selected + 1 : app_position;
    if (position > 0)
      snprintf(page, sizeof(page), "%d/%d", std::min(position, app_total),
               app_total);
  }
  const bool status_title = l.reference_list && h <= 90 && header_status;
  const bool status_row = (l.reference_list || l.round()) && h > 90 && header_status;
  const char *trailing = !l.reference_list && !status_row && header_status ? header_status : page;
  const auto header = l.span(y0, m.header);
  const bool show_position = header.width >= 48 && *trailing &&
      (!status_title || text_metrics::width(header_status) + text_metrics::width(trailing) + 8 <= header.width);
  const bool touch_back = touch && !root_view;
  const auto back = touch_back_box(l, true);
  const int menu = touch && view_switch ? touch_menu_width(l, view_switch) + 2 : 0;
  const int counter_size = h <= 90 ? 12 : type.caption;
  const int caption_width = styled_width(trailing, counter_size);
  const int page_width = std::min(caption_width + (l.reference_list ? l.card_margin : 4),
                                 std::max(0, header.width - menu - 32));
  const int right_width = menu + (show_position ? page_width : 0);
  if (m.header) {
    const int padding = l.reference_list ? l.card_margin : 2 * l.spacing();
    const int leading = touch_back ? back.width : 0;
    const int status_height = status_row ? notice_height(l, b, header_status, header.width - 2 * padding) : 0;
    const int title_height = l.reference_list ? list_heading_height(h, title_size, type.gap)
        : m.header - 2 - (status_row ? status_height + type.gap : 0);
    const int heading_height = title_height;
    const int heading_top = y0;
    const auto *label = status_title ? header_status : heading;
    const int title_limit = header.width - leading - right_width - padding;
    const int title_width = label_box_width(label, title_size, title_limit - padding, title_limit - 1);
    preview_element("title", header.x + leading + padding, heading_top,
                    title_width, heading_height, label, title_size, fg);
    heading_in(b, header.x + leading + padding, heading_top, title_width,
               heading_height, label, fg, bg, title_size, localized_heading);
    if (show_position) {
      const int right = header.x + header.width - menu;
      preview_element(trailing == page ? "page" : "notice", right - page_width, y0,
                      page_width, title_height, trailing, type.caption, muted);
      if (l.reference_list && caption_width <= page_width) {
        heading_in(b, right - l.card_margin - caption_width, heading_top,
                   caption_width, heading_height, trailing, muted, muted,
                   counter_size > 12 ? counter_size : 0);
      } else {
        heading_in(b, right - page_width, y0, page_width, title_height, trailing, muted, muted,
                   counter_size > 12 ? counter_size : 0, header_status != nullptr);
      }
    }
    const int rule_inset = list_footer(l) && touch ? l.spacing() + 1 : 2;
    if (!l.reference_list || h > 90)
      b.DisplayRect(header.x + padding, y0 + (l.reference_list || status_row ? title_height - 1 : m.header - rule_inset),
                    header.width - 2 * padding, 1, colors.line);
    if (status_row) {
      const auto band = l.span(y0 + title_height + type.gap, status_height);
      const int width = band.width - 2 * padding;
      preview_element("notice", band.x + padding, band.y, band.width - 2 * padding,
                      band.height, header_status, type.caption, muted);
      if (b.AllowsTextAnimation() || styled_width(header_status, type.caption) <= width)
        heading_in(b, band.x + padding, band.y, width, band.height, header_status, muted, muted,
                   type.caption > 12 ? type.caption : 0, true);
      else
        wrapped_in(b, band.x + padding, band.y, width, band.height,
                   fitting_label(header_status, width), muted);
    }
  }
  if (touch) {
    if (touch_back)
      draw_back_chevron(b, back);
    if (view_switch)
      draw_view_switch(b, touch_menu_box(l, view_switch), view_switch, type.caption);
    line_background = bg;
  }
  int row_count = cards_count;
  bool return_only = false;
  if (total == 1) {
    return_only = only_row.placeholder && !touch && !root_view;
    const int reserve = return_only ? styled_height(type.caption) + 2 * type.gap : 0;
    const int body_height = std::min(m.count * m.row, h - m.header - reserve);
    if (!only_row.interactive && body_height >= 28) {
      const auto band = l.span(y0 + m.header, body_height);
      const int inset = l.spacing();
      content_status(b, {band.x + inset, band.y, band.width - 2 * inset, band.height},
                     only_row.title, loading, colors, type);
      row_count = 0;
    }
  }
  for (int i = 0; i < l.capacity() && scroll + i < row_count; ++i) {
    const auto cell = l.reference_list ? l.card_box(i, row_count - scroll) : l.cell(i);
    const auto target = l.item_box(i, row_count - scroll, mono, touch);
    const int x = cell.x, y = cell.y, w = cell.width;
    Row row;
    if (total == 1)
      row = only_row;
    else
      get_row(scroll + i, &row);
    const bool focused = row.selected && (row.interactive || (!touch && total > 1));
    const uint16_t ink = focused && mono ? bg : fg;
    line_background = focused ? colors.selected : bg;
#ifdef XIAOKE_PREVIEW_ELEMENTS
    if (row.preview_role)
      preview_element(row.preview_role, target.x, target.y, target.width, target.height, row.title);
#endif
    if (two_line && row.interactive) {
      preview_element("card", target.x, target.y, target.width, target.height,
                      row.title, 12, line_background, focused);
      b.DisplayRect(target.x, target.y, target.width, target.height, line_background);
      text_in(b, x, y, w, m.row, row.title, focused && !mono ? accent : ink, 1, row.localized_title);
    } else if (row.placeholder) {
      const int preferred_inset = l.spacing();
      const int text_width = styled_width(row.title, type.body);
      const int inset = l.round_inset && text_width <= cell.width - 2
          ? std::min(preferred_inset, (cell.width - text_width) / 2) : preferred_inset;
      content_status(b, {cell.x + inset, cell.y, cell.width - 2 * inset,
                         cell.height - (l.reference_list ? 0 : l.row_gap)}, row.title, loading, colors, type);
    } else if (!row.interactive) {
      // System values are informational. Keep the text aligned like a list,
      // but remove the rounded fill and action affordance that imply a tap.
      preview_element("list-information", target.x, target.y, target.width, target.height, row.title);
      const int padding = h <= 90 ? 5 : 14;
      if (focused)
        surface(b, {x + 2, y + 1, w - 4, cell.height - 2}, colors.selected, bg,
                h <= 90 ? 0 : 5);
      const FieldCopy field = info_row_copy(cell, h, row, type);
      const auto copy = field.box;
      const int limit = w - padding - 1;
      const uint16_t value_ink = mono ? ink : muted;
      if (*row.subtitle && copy.height < 24) {
        char field[sizeof(row.title) + sizeof(row.subtitle) + 2];
        snprintf(field, sizeof(field), "%s: %s", row.title, row.subtitle);
        text_in(b, copy.x, copy.y, label_box_width(field, 12, copy.width, limit), copy.height, field, ink);
      } else if (*row.subtitle && field_copy_fits(field)) {
        const int spare = copy.height - field.label_height - field.value_height;
        const int gap = std::min(spare, type.gap);
        const int top = copy.y + (spare - gap) / 2;
        draw_field_lines(b, {copy.x, top, copy.width, field.label_height}, row.title,
                         type.body, ink);
        draw_field_lines(b, {copy.x, top + field.label_height + gap, copy.width, field.value_height},
                         row.subtitle, type.caption, value_ink);
      } else if (*row.subtitle) {
        const TextLine fields[] = {{row.title, ink}, {row.subtitle, value_ink}};
        text_group(b, copy.x, copy.y, copy.width, copy.height, fields, line_background);
      } else if (text_metrics::width(row.title) > copy.width ||
                 !app_text_group(b, copy.x, copy.y, copy.width, copy.height, row, ink,
                                 value_ink, compact, title_size, line_background)) {
        text_in(b, copy.x, copy.y, copy.width, copy.height, row.title, ink, 1, row.localized_title);
      }
    } else if (l.draws_cards(mono)) {
      const uint16_t card = focused ? line_background : colors.surface;
      const int gap = type.gap;
      const int card_height = target.height, card_top = target.y;
      preview_element("card", target.x, card_top, target.width, card_height,
                      row.title, type.body, card, focused);
      surface(b, target, card, bg,
              2 * gap, !l.reference_list || h > 90);
      const int icon = row.app && !mono && h >= 160 && l.width >= 140 && w >= 116
          ? std::min(card_height - 2 * gap, std::max(l.reference_list ? 32 : 24, type.control)) : 0;
      int left = target.x + gap, available = target.width - 2 * gap;
      if (icon) {
        draw_app_icon(b, {left, card_top + (card_height - icon) / 2, icon, icon}, row.art);
        left += icon + gap;
        available -= icon + gap;
      }
      const int body_size = column_picker ? column_size : type.body;
      if (row.localized_title)
        available = label_box_width(row.title, body_size, available,
                                    target.x + target.width - left - 1);
      const auto color = focused && !mono ? accent : ink;
      if (!column_picker && !row.app && row.localized_title && !*row.subtitle && body_size > 12) {
        const auto *label = fitting_label(row.title, available, [body_size](uint32_t cp) {
          return heading_font::advance(cp, body_size);
        });
        const int height = field_line_height(label, available, body_size);
        if (height > styled_height(body_size) && height <= card_height) {
          draw_field_lines(b, {left, card_top + (card_height - height) / 2, available, height},
                           label, body_size, color);
          continue;
        }
      }
      app_text_group(b, left, card_top, available, card_height, row, color, mono ? ink : muted,
                     l.reference_list && h < 160, body_size > 12 ? body_size : 0,
                     card, catalog && h >= 160 ? type.caption : 12);
    } else {
      preview_element("row", target.x, target.y, target.width, target.height,
                      row.title, 12, line_background, focused);
      if (row.selected)
        surface(b, target, colors.selected, bg,
                h <= 90 ? 0 : 5);
      if (!app_text_group(
              b, x + 5, y + 1, w - 12,
              m.row - 2, row, ink, row.selected && mono ? bg : muted, compact,
              m.row >= 44 ? (column_picker ? column_size : title_size) : 0, line_background))
        text_in(b, x + 5, y + 1, w - 12, m.row - 2, row.title, ink, 1,
                row.localized_title);
    }
  }
  line_background = bg;
  if (!l.reference_list && !l.round() && l.cards && total > l.capacity()) {
    const int track = m.count * m.row - 4;
    const int thumb =
        std::max(8, track * l.capacity() / total);
    b.DisplayRect(l.x + l.width - 4, y0 + m.header + 2, 2, track, colors.line);
    b.DisplayRect(l.x + l.width - 4,
                  y0 + m.header + 2 +
                      (track - thumb) * selected / std::max(1, total - 1),
                  2, thumb, accent);
  }
  hint = navigation_hint(b, voice, root_view);
  if (touch) {
    const auto status_band = status_box(type.caption, row_count);
    if (type.caption > 12 && status_band.height >= styled_height(type.caption) &&
        styled_width(status, type.caption) <= status_band.width - 6)
      heading_in(b, status_band.x + 3, status_band.y, status_band.width - 6, status_band.height,
                 status, accent, accent, type.caption);
    else if (status_band.height >= 12)
      footer_in(b, status_band.x + 3, status_band.y, status_band.width - 6, status_band.height, status, accent, bg);
    if (voice)
      touch_button(b, mic.x, mic.y, mic.width, mic.height,
                   i18n_text(voice_active ? "End voice" : "Voice apps"), type.caption);
  } else if (column_hint) {
    draw_column_key_hint(b, l, colors, type.caption);
  } else if (return_only) {
    char label[160]{};
    back_key_hint(b, label, sizeof(label));
    const int height = styled_height(type.caption);
    const auto band = l.span(y0 + h - height - type.gap, height);
    const int inset = 2 * type.gap;
    preview_element("back-key-hint", band.x + inset, band.y, band.width - 2 * inset,
                    height, label, type.caption);
    heading_in(b, band.x + inset, band.y, band.width - 2 * inset, height, label,
               muted, muted, type.caption > 12 ? type.caption : 0);
  } else if (l.return_rail) {
    Row back;
    get_row(total - 1, &back);
    const Box box{l.x + l.card_margin, y0 + h - type.control - type.gap,
                  l.width - 2 * l.card_margin, type.control};
    const auto fill = back.selected ? colors.primary : h <= 90 ? bg : colors.secondary;
    preview_element("control", box.x, box.y, box.width, box.height, back.title,
                    type.caption, fill, back.selected);
    surface(b, box, fill, bg, h <= 90 ? 0 : box.height / 2);
    line_background = fill;
    const auto label = i18n_text("BACK");
    const int width = std::min(box.width, styled_width(label, type.caption));
    const auto ink = back.selected ? colors.on_primary : fg;
    heading_in(b, box.x + (box.width - width) / 2, box.y, width, box.height,
               label, ink, ink, type.caption > 12 ? type.caption : 0);
  } else if (l.reference_list && (!status || !*status)) {
  } else if (h > 80 && !l.reference_list) {
    b.DisplayRect(footer.x + 4, footer_y, footer.width - 8, 1, colors.line);
    const bool has_status = status && *status;
    if (styled_footer) {
      preview_element("navigation-hint", footer.x + 4, footer_y + 1, footer.width - 8, m.footer - 1, hint);
      heading_in(b, footer.x + 4, footer_y + 1, footer.width - 8, m.footer - 1,
                 hint, muted, muted, type.caption > 12 ? type.caption : 0);
    } else if (!b.AllowsTextAnimation()) {
      if (has_status)
        text_in(b, footer.x + 4, footer_y + 1, footer.width - 8, 14, status, accent);
      preview_element("navigation-hint", footer.x + 4, footer_y + 16, footer.width - 8, m.footer - 16, hint);
      wrapped_in(b, footer.x + 4, footer_y + 16, footer.width - 8, m.footer - 16, hint, muted);
      finish_text_frame();
      b.DisplayFlush();
      return;
    } else {
      if (has_status)
        text_in(b, footer.x + 4, footer_y + 1, footer.width - 8, m.footer / 2 - 1, status, accent);
      const int start = has_status ? m.footer / 2 : 1;
      preview_element("navigation-hint", footer.x + 4, footer_y + start, footer.width - 8, m.footer - start, hint);
      footer_in(b, footer.x + 4, footer_y + start, footer.width - 8, m.footer - start, hint, muted, bg);
    }
  } else {
    // A small footer shows one useful sentence, without board IDs or
    // abbreviations.
    const char *label = status && *status ? status : hint;
    if (type.caption > 12 && m.footer >= styled_height(type.caption) &&
        styled_width(label, type.caption) <= footer.width - 4)
      heading_in(b, footer.x + 2, footer_y, footer.width - 4, m.footer,
                 label, muted, muted, type.caption);
    else
      footer_in(b, footer.x + 2, footer_y, footer.width - 4, m.footer, label, muted, bg);
  }
  finish_text_frame();
  b.DisplayFlush();
}

inline Box message_back_box(const Layout &l) {
  const int gap = l.spacing();
  const int height = std::min(44, (l.height - l.items.header) / 3);
  const auto band = l.span(l.y + l.height - height - gap, height);
  const int width = std::min(160, band.width - 2 * gap);
  return {band.x + (band.width - width) / 2, band.y, width, height};
}
inline void message(Board &b, const char *heading, const char *first,
                    const char *second, const char *third, const char *status,
                    bool touch_back = false, bool loading = false) {
  const Layout l = layout(b);
  const auto colors = display_palette(b);
  begin_text_frame();
  line_background = colors.background;
  const int header = l.items.header;
  const auto head = l.span(l.y, header);
  b.DisplayClear(colors.background);
  preview_element("title", head.x + 4, l.y, head.width - 8, header - 1,
                  heading, heading_size(l, b.MonochromeDisplay()), colors.text);
  heading_in(b, head.x + 4, l.y, head.width - 8, header - 1, heading, colors.text,
             line_background, heading_size(l, b.MonochromeDisplay()), true);
  b.DisplayRect(head.x + 1, l.y + header - 1, head.width - 2, 1, colors.line);
  const bool has_status = status && *status;
  const auto back = message_back_box(l);
  const int footer = touch_back ? l.y + l.height - back.y + l.spacing()
                    : has_status && l.height > 40 ? 14 : 0;
  const int body_height = l.height - header - footer;
  const auto area = l.span(l.y + header, body_height);
  const TextLine body[] = {{first, colors.text}, {second, colors.text}, {third, colors.muted}};
  if (first && *first && (!second || !*second) && (!third || !*third) &&
      !has_status && body_height >= 28) {
    content_status(b, {area.x + 4, area.y, area.width - 8, body_height},
                   first, loading, colors, l.type());
  } else if ((has_status && !footer) ||
      !text_group(b, area.x + 2, area.y, area.width - 4, body_height, body,
                  line_background)) {
    char details[640]{};
    snprintf(details, sizeof(details), "%s%s%s%s%s%s%s", first ? first : "",
             second && *second ? " / " : "", second ? second : "",
             third && *third ? " / " : "", third ? third : "",
             has_status ? " / " : "", has_status ? status : "");
    text_metrics::trim_invalid_tail(details);
    const auto text = touch_back ? area : l.span(l.y + header, l.height - header);
    text_in(b, text.x + 2, text.y, text.width - 4, text.height, details,
            colors.text);
  } else {
    if (has_status && !touch_back) {
      const auto band = l.span(l.y + l.height - footer, footer);
      footer_in(b, band.x + 2, band.y, band.width - 4, footer,
                status, colors.accent, colors.background);
    }
  }
  if (touch_back)
    touch_button(b, back.x, back.y, back.width, back.height,
                 has_status ? status : i18n_text("BACK"));
  finish_text_frame();
  b.DisplayFlush();
}
inline constexpr char wifi_setup_address[] = "192.168.4.1";
inline int wifi_setup(Board &b, const char *ssid, const char *note,
                      const char *hint, bool back_action, unsigned phase = 0,
                      bool paint = true, bool connecting = false) {
  const auto l = layout(b);
  const auto c = display_palette(b);
  const auto back = message_back_box(l);
  const bool compact = l.height <= 80;
  const int header = back_action && l.height <= 40 ? 0 : l.items.header;
  const int body_y = l.y + header;
  const int bottom = back_action ? back.y : l.y + l.height;
  const auto area = l.span(body_y, bottom - body_y);
  const int inset = compact ? 2 : 2 * l.spacing();
  const int width = area.width - 2 * inset;
  const auto type = l.type();
  const bool animated = connecting && !b.MonochromeDisplay() && b.AllowsTextAnimation();
  const auto indicator_for = [&](int height) {
    return animated && area.height >= 3 * height + 38 ? 30 : 0;
  };
  const char *values[] = {ssid, wifi_setup_address, note, hint};
  const int native_height = styled_height(type.body) + type.gap;
  int value_count = 0;
  bool use_native = !compact && type.body > 12;
  for (const auto *value : values) {
    if (!value || !*value) continue;
    ++value_count;
    use_native &= styled_width(value, type.body) <= width;
  }
  const int native_indicator = indicator_for(native_height);
  use_native &= value_count * native_height + (native_indicator ? native_indicator + type.gap : 0) <= area.height;
  const int line_height = use_native ? native_height : compact ? 12 : type.body + type.gap;
  const int indicator = indicator_for(line_height);
  const int reserved = indicator ? indicator + l.spacing() : 0;
  const int capacity = std::max(1, (area.height - reserved) / line_height);
  int lines = use_native ? value_count : 0;
  if (!use_native)
    for (const auto *value : values)
      lines += text_metrics::page_count(value, width);
  const int pages = std::max(1, (lines + capacity - 1) / capacity);
  if (!paint)
    return pages;
  const int start = int(phase % pages) * capacity;
  int top = body_y + std::max(0, (area.height - reserved -
                    std::min(capacity, lines - start) * line_height) / 2);
  begin_text_frame();
  line_background = c.background;
  b.DisplayClear(c.background);
  if (header) {
    const auto band = l.span(l.y, header);
    const int size = use_native ? (b.MonochromeDisplay() && type.title == 18 ? 16 : type.title)
                                : heading_size(l, b.MonochromeDisplay());
    preview_element("title", band.x + inset, l.y, band.width - 2 * inset, header,
                    i18n_text("WIFI SETUP"), size, c.text);
    heading_in(b, band.x + inset, l.y, band.width - 2 * inset, header,
               i18n_text("WIFI SETUP"), c.text, c.background, size);
  }
  if (indicator) {
    activity = {area.x + (area.width - indicator) / 2, top, -1, c.accent,
                c.background, true, c.line, indicator};
    activity.draw(b, esp_timer_get_time());
    top += reserved;
  }
  int row = 0;
  for (int i = 0; i < 4; ++i) {
    if (!values[i] || !*values[i]) continue;
    if (use_native) {
      const auto ink = i < 2 ? c.text : c.muted;
      centered_value(b, {area.x + inset, top + line_height * row++, width, line_height},
                     values[i], type.body, ink);
      continue;
    }
    const int count = text_metrics::page_count(values[i], width);
    for (int part = std::max(0, start - row);
         part < count && row + part < start + capacity; ++part) {
      char line[128]{};
      text_metrics::page(line, sizeof(line), values[i], width, part);
      const int y = top + line_height * (row + part - start);
      const int length = text_metrics::width(line);
      const int x = area.x + (area.width - length) / 2;
      text_in(b, x, y, length, line_height, line, i < 2 ? c.text : c.muted);
    }
    row += count;
  }
  if (back_action)
    touch_button(b, back.x, back.y, back.width, back.height, i18n_text("BACK"));
  finish_text_frame();
  b.DisplayFlush();
  return pages;
}
// Full summary is read vertically, without animated paragraph fragments.
inline int reading_limit(const Board &b, const char *value, int width = -1) {
  const auto l = layout(b);
  const int height = l.height - l.items.header - l.items.footer;
  const int font = VerticalReader::line_height(l.type().body) <= height ? l.type().body : 12;
  const int capacity =
      std::max(1, height / VerticalReader::line_height(font));
  const int padding = b.HasPointer() && touch_toolbar(l) ? 2 * l.spacing() : 4;
  const auto band = l.span(l.y + l.items.header, l.height - l.items.header - l.items.footer);
  return std::max(0, VerticalReader::line_count(
      value, width > 0 ? width : band.width - 2 * padding, font) - capacity);
}
enum class ActionStyle { Secondary, Primary, Destructive, ConfirmRemove, Cancel, Back };
struct ActionLabel {
  char text[96]{};
  ActionStyle style = ActionStyle::Secondary;
};
inline int action_row_gap(const Layout &l, Typography type, int width) {
  if (l.height <= 40) return 1;
  // Medium circular displays use the compact gap even when the chord is wide.
  return width >= 320 && (!l.round() || type.gap >= 8) ? 2 * type.gap : type.gap;
}
[[gnu::noinline]] inline Box action_box(const Layout &l, int index, int count,
                                        bool bottom_rail = false, bool detail = false, bool column_hint = false) {
  const auto type = l.type();
#if !CONFIG_ESPTOOLPY_FLASHSIZE_4MB
  if (detail && !l.round() && l.width >= 680 && l.height >= 300 && l.width * 100 >= l.height * 135) {
    const int inner = l.width - 4 * type.gap;
    const int left = (3 * (inner - 3 * type.gap) + 2) / 5;
    const int width = inner - left - 3 * type.gap;
    const int gap = width < 320 ? type.gap : 2 * type.gap;
    const int space = width - gap * (count - 1);
    const int start = index * (space / count) + std::min(index, space % count);
    const int y = l.y + type.title + 3 * type.gap + (112 - type.control) / 2;
    return {l.x + 5 * type.gap + left + index * gap + start, y,
            space / count + (index < space % count), type.control};
  }
#else
  (void)detail;
#endif
  const bool bottom_aligned = !l.round() && (l.height <= 90 || !bottom_rail || list_footer(l));
  int footer = bottom_aligned ? (l.height <= 40 ? 0 : type.gap) +
                                   (column_hint ? styled_height(type.caption) + 2 * type.gap : 0)
                              : l.items.footer;
  int round_width = 0;
#if !defined(XIAOKE_ROUND_LAYOUT) || XIAOKE_ROUND_LAYOUT
  if (l.round() && !bottom_rail) {
    round_width = (l.radius + 3) * 14 / 10;
    footer = (l.height - round_width) / 2 + type.gap;
    if (column_hint)
      footer = std::max(footer, std::max(2 * type.gap, l.items.footer / 2) +
                                styled_height(type.caption) + type.gap);
  }
#endif
  const int body = l.height - l.items.header - footer;
  const int target_height = l.round() && l.width >= 148 && l.height >= 100
      ? std::max(24, type.control) : type.control;
  const int height = std::min(target_height, body);
  const bool two_rows = l.width <= 72 && count >= 3 && body >= 2 * height + type.gap + 12;
  int top = l.y + l.height - footer - height;
  if (two_rows) {
    const int first_row = (count + 1) / 2;
    if (index < first_row) {
      top -= height + type.gap;
      count = first_row;
    } else {
      index -= first_row;
      count -= first_row;
    }
  }
  // The painted band is half-open. Its last visible row is top+height-1.
  auto band = l.span(top, l.round() ? std::max(1, height - 1) : height);
  if (round_width && band.width > round_width) {
    band.x += (band.width - round_width) / 2;
    band.width = round_width;
  }
  const int margin = (round_width ? round_width >= 180 : l.width >= 180 && l.height >= 180)
                         ? 2 * type.gap : type.gap;
  const int gap = action_row_gap(l, type, band.width - 2 * margin);
  const int available = band.width - 2 * margin - gap * (count - 1);
  const int base = available / count;
  const int extra = available % count;
  const int left = index * base + std::min(index, extra);
  return {band.x + margin + gap * index + left, band.y,
          base + (index < extra), height};
}
inline bool detail_reader_link(const Layout &l) {
  return l.width >= 208 && l.height >= 185;
}
inline int detail_cover(const Layout &l, Box body) {
  if (body.width < 196 || body.height < 106)
    return 0;
  const auto type = l.type();
  return type.control >= 56 ? 112 : type.control >= 48 ? 88
                           : body.width >= 320 ? 64 : 48;
}
inline bool wide_detail(const Layout &l) {
#if CONFIG_ESPTOOLPY_FLASHSIZE_4MB
  (void)l;
  return false;
#else
  return !l.round() && l.width >= 680 && l.height >= 300 && l.width * 100 >= l.height * 135;
#endif
}
[[gnu::noinline]] inline Box detail_reader_box(const Layout &l, int count,
                                               const char *version, bool mono, bool bottom_rail,
                                               const char *label) {
  const int top = l.y + l.items.header;
  const auto body = l.span(top, action_box(l, 0, count, bottom_rail).y - top);
  const int gap = l.spacing();
  const bool wide = wide_detail(l);
  const int cover = mono ? 0 : wide ? 112 : detail_cover(l, body);
  const int left = body.x + 2 * gap + (cover ? cover + (wide ? 2 : 1) * gap : 0);
  const int end = wide ? action_box(l, 0, count, bottom_rail, true).x - 3 * gap
                       : body.x + body.width - 2 * gap;
  const auto type = l.type();
  const int caption = type.caption;
  const int label_width = std::min(end - left, styled_width(label, caption) + 4);
  const int x = std::min(end - label_width, left + styled_width(version, caption) + gap);
  const int y = wide ? l.y + 2 * type.title + 4 * gap : top + gap;
  return {x, y, label_width, std::max(16, styled_height(caption))};
}
inline Box remove_dialog(const Layout &l) {
  const auto t = l.type();
  const int height = styled_height(t.title) + styled_height(t.body) + styled_height(t.caption) +
                     t.control + 5 * t.gap;
  const int y = l.y + (l.height - height) / 2;
  const auto band = l.span(y, height + 2);
  const int width = std::min(320 + 4 * t.gap, band.width - 2 * t.gap);
  return {band.x + (band.width - width) / 2, y, width, height};
}
inline Box remove_action_box(const Layout &l, int index) {
  const auto card = remove_dialog(l);
  const auto t = l.type();
  const int gap = action_row_gap(l, t, l.width - 4 * t.gap);
  const int available = card.width - 2 * t.gap - gap;
  const int first = (available + 1) / 2;
  return {card.x + t.gap + (index ? first + gap : 0),
          card.y + card.height - t.gap - t.control, index ? available - first : first, t.control};
}
inline Box info_area(const Layout &l, int bottom) {
  const auto type = l.type();
  const int margin = 2 * type.gap;
  const int reference_width = l.round() ? (l.width + 6) * 7 / 10 : l.width;
  const int reference_top = l.round() ? l.y + (l.height - reference_width) / 2 : l.y;
  const int top = reference_top + type.title + 3 * type.gap;
  const auto span = l.span(top, std::max(0, bottom - top));
  const int width = std::min(span.width, reference_width) - 2 * margin;
  const int x = l.round() ? l.x + (l.width - reference_width) / 2 + margin
                          : l.x + (l.width - width) / 2;
  return {std::max(x, span.x + margin), top, width, std::max(0, bottom - top)};
}
inline int info_columns(const Layout &l) {
  return info_area(l, action_box(l, 0, 1).y).width >= 420 ? 2 : 1;
}
inline bool action_screen_info(const Layout &l) {
  const int body = action_box(l, 0, 1).y - (l.y + l.items.header);
  return body >= 56 / info_columns(l) + 14;
}
inline Box action_favorite_box(const Layout &l, bool visible) {
  const auto band = l.span(l.y, l.items.header);
  const auto type = l.type();
  const int label = std::max(styled_width(i18n_text("Save"), type.caption),
                             styled_width(i18n_text("Unsave"), type.caption));
  const int width = visible ? std::min(band.width / 3, std::max(82, label + type.gap)) : 0;
  return {band.x + band.width - width, l.y, width, l.items.header - 3};
}
inline ControlLabelFit action_label_fit(Box box, const char *label, int size) {
  const int inset = box.width <= 36 ? 0 : std::min(size > 12 ? 3 : 2, box.width / 16);
  return control_label_fit(box, label, size, inset, std::min(inset, 1));
}
template <typename BoxFor>
inline int action_row_caption(const ActionLabel *actions, int count, int caption, BoxFor box_for) {
  const auto fits = [&](int size) {
    for (int i = 0; i < count; ++i)
      if (!action_label_fit(box_for(i), actions[i].text, size).fits)
        return false;
    return true;
  };
  if (caption > 12 && fits(caption))
    return caption;
  for (int size = 12; size >= 8; --size) {
    if (fits(size))
      return size;
  }
  return 12;
}
inline void draw_action(Board &b, Box box, const ActionLabel &action, bool selected,
                        bool flat, const Palette &colors, bool prominent, int caption) {
  const bool mono = b.MonochromeDisplay();
  const bool destructive = action.style == ActionStyle::Destructive ||
                           action.style == ActionStyle::ConfirmRemove;
  const bool filled = selected || (prominent && action.style != ActionStyle::Cancel);
  const bool rounded = !mono && !flat;
  const uint16_t background = mono ? (selected ? colors.selected : colors.background)
      : filled ? (destructive ? rgb565(0xe9152d) : colors.primary)
      : flat ? colors.background
      : action.style == ActionStyle::Back || action.style == ActionStyle::Cancel
          ? colors.secondary : colors.surface;
  const uint16_t ink = mono ? (selected ? colors.on_primary : colors.text)
      : filled ? colors.on_primary : destructive ? colors.danger : colors.text;
  auto fit = action_label_fit(box, action.text, caption);
  if (!fit.fits && !b.AllowsTextAnimation())
    fit = control_label_fit(box, action.text, caption, 0, 0);
  preview_element("control", box.x, box.y, box.width, box.height, action.text,
                  caption, background, selected || (prominent && filled));
  surface(b, box, background, colors.background, rounded ? box.height / 2 : 0,
          rounded && background != colors.background);
  line_background = background;
  heading_in(b, box.x + (box.width - fit.pixels) / 2, box.y, fit.pixels,
             box.height, fit.text, ink, ink, caption == 12 ? 0 : caption);
}
inline void render_remove_dialog(Board &b, const char *title, const char *app, const char *status,
                                 const ActionLabel *actions, int selected) {
  const auto l = layout(b);
  auto colors = display_palette(b);
  auto t = l.type();
  const auto card = remove_dialog(l);
  const int inset = 2 * t.gap;
  const int width = card.width - 2 * inset;
  if (styled_width(app, t.body) > width || styled_width(status, t.caption) > width)
    t.caption = 12;
  const auto control_box = [&](int i) { return remove_action_box(l, i); };
  const int caption = action_row_caption(actions, 2, t.caption, control_box);
  t.caption = std::max(12, caption);
  if (caption < 12)
    t.body = 12;
  begin_text_frame();
  b.DisplayClear(colors.background);
  surface(b, card, colors.surface, colors.background, 18, true);
  preview_element("confirm-dialog", card.x, card.y, card.width, card.height, title);
  colors.background = colors.surface;
  colors.secondary = colors.surface;
  line_background = colors.background;
  const int x = card.x + inset;
  const int title_height = styled_height(t.title);
  const int title_top = card.y + t.gap;
  preview_element("title", x, title_top, width, title_height, title, t.title, colors.text);
  centered_value(b, {x, title_top, width, title_height}, title, t.title, colors.text, true);
  const bool has_status = status && *status;
  const int first = title_top + title_height + t.gap;
  const int body_height = styled_height(t.body);
  const int status_height = styled_height(t.caption);
  centered_value(b, {x, first, width, body_height + (has_status ? 0 : status_height)},
                 app, t.body, colors.muted, true);
  if (has_status)
    centered_value(b, {x, first + body_height, width, status_height}, status, t.caption, colors.text, true);
  const int controls_top = remove_action_box(l, 0).y;
  b.DisplayRect(x, controls_top - t.gap, width, 1, colors.line);
  b.DisplayRect(card.x + card.width / 2, controls_top, 1, t.control, colors.line);
  for (int i = 0; i < 2; ++i)
    draw_action(b, control_box(i), actions[i], i == selected, false, colors,
                selected < 0 && i == 0 && actions[i].style == ActionStyle::Primary, caption);
  finish_text_frame();
  b.DisplayFlush();
}
inline void render_actions(Board &b, const char *title, const char *first,
                           const char *second, const char *status,
                           const ActionLabel *actions, int count, int selected,
                           bool voice, bool detail = false,
                           const char *favorite = nullptr, int progress = -1,
                           const InfoField *information = nullptr, int info_count = 0,
                           bool installing = false, const char *view_switch = nullptr,
                           bool loading = false, const CardIcon *art = nullptr,
                           const char *reader = nullptr, bool reader_focused = false,
                           bool registration = false, bool root_view = false) {
  const auto l = layout(b);
  const bool mono = b.MonochromeDisplay(), touch = b.HasPointer();
  const auto colors = display_palette(b);
  begin_text_frame();
  line_background = colors.background;
  b.DisplayClear(colors.background);
  const auto menu = touch_menu_box(l, view_switch);
  const auto save = action_favorite_box(l, favorite != nullptr);
  auto type = l.type();
  const int padding = l.spacing();
  const int title_right = touch && view_switch ? menu.x : save.x;
  char compact_header[256]{};
  const char *head = title;
  const int footer = l.y + l.height - l.items.footer;
  const bool column_hint = show_column_key_hint(b, root_view);
  const int body_top = l.y + l.items.header;
  const bool wide = detail && wide_detail(l);
  if (wide)
    head = i18n_text("App details");
  const bool bottom_rail = touch && (l.round() || voice);
  const int bottom = count && !wide ? action_box(l, 0, count, bottom_rail, false, column_hint).y : footer;
  const int body_height = bottom - body_top;
  const int footer_top = l.round() && count && !touch
                             ? std::max(footer, bottom + type.control + padding) : footer;
  const int footer_height = l.y + l.height - footer_top;
  const bool key_footer = !touch && !column_hint && footer_height >= 12 && l.height > 90 &&
                          (l.round() || count == 0);
  if (key_footer && !detail) {
    const auto band = l.span(footer_top, footer_height);
    if (styled_height(type.caption) > band.height ||
        styled_width(navigation_hint(b, voice), type.caption) > band.width - 4)
      type.caption = 12;
  }
  const auto header = l.span(l.y, l.items.header);
  const auto body = l.span(body_top, body_height);
  const int copy_left_inset = detail || information ? 2 * padding : padding;
  const int copy_width = wide ? (3 * (l.width - 7 * padding) + 2) / 5
                              : body.width - 2 * padding - copy_left_inset;
  const int wide_cover = wide ? 112 : 0;
  const int wide_name_left = body.x + wide_cover + 4 * padding;
  const int wide_name_width = copy_width - wide_cover - 2 * padding;
  int wide_name_size = type.title;
  if (wide && !mono && styled_width(title, wide_name_size) > wide_name_width) {
    wide_name_size = type.body;
    if (styled_width(title, wide_name_size) > wide_name_width) {
      // Keep long app names in the detail header's existing reading window.
      wide_name_size = 12;
      type.caption = 12;
    }
  }
  if ((status && *status && styled_width(status, type.caption) > copy_width) ||
      (favorite && styled_width(fitting_label(favorite, save.width - padding,
                                [size = type.caption](uint32_t cp) { return heading_font::advance(cp, size); }),
                               type.caption) > save.width - padding) ||
      (column_hint && styled_width(column_key_hint(b), type.caption) >
                          column_key_hint_box(b, l, type.caption).width))
    type.caption = 12;
  auto field_layout = l;
  if (information) {
    if (!l.round()) {
      field_layout.x = b.DisplaySafeInset();
      field_layout.width = b.DisplayWidth() - 2 * field_layout.x;
    }
    const int columns = info_columns(field_layout);
    const auto fields = info_area(field_layout, bottom);
    const int cell_width = (fields.width - (columns - 1) * 3 * padding) / columns;
    const int rows = (info_count + columns - 1) / columns;
    const bool stacked = columns > 1 && fields.height - (rows - 1) * 2 * padding >= rows * 28;
    for (int i = 0; i < info_count; ++i) {
      const auto &field = information[i];
      const int value_size = field.fit_value ? type.caption : type.body;
      const int value_limit = stacked ? cell_width : field.fit_value ? std::max(cell_width / 2,
          cell_width - styled_width(field.label, type.caption) - padding) : cell_width / 2;
      if (styled_width(field.value, value_size) > value_limit)
        type.caption = 12;
    }
  }
  const auto control_box = [&](int i) { return action_box(l, i, count, bottom_rail, detail, column_hint); };
  const int action_caption = action_row_caption(actions, count, type.caption, control_box);
  // A narrow row can require a smaller label. Share the established 12 px
  // tier for the other copy so the action does not create a fourth tier.
  type.caption = std::max(12, action_caption);
  if (action_caption < 12)
    type.body = 12;
  const int registration_size = mono && type.title == 18 ? 16 : type.title;
  const int path_lines = registration && second && *second
      ? VerticalReader::line_count(second, body.width - 3 * padding, type.body) : 0;
  const int path_line_height = std::max(styled_height(type.body), (type.body * 145 + 50) / 100);
  const int path_height = path_lines ? styled_height(type.body) + (path_lines - 1) * path_line_height : 0;
  const int required_registration_height = std::max(16, styled_height(registration_size)) + path_height +
      padding + (status && *status ? std::max(14, styled_height(type.caption)) : 0);
  const bool compact_registration = registration && first && *first &&
      (l.height <= 90 || body_height < required_registration_height);
  const bool pin_micro_code = compact_registration && body_height < 26;
  const bool pin_code = compact_registration && !pin_micro_code;
  char registration_note[320]{};
  if (compact_registration) {
    snprintf(registration_note, sizeof(registration_note), "%s%s%s", status ? status : "",
             status && *status && second && *second ? " · " : "", second ? second : "");
    text_metrics::trim_invalid_tail(registration_note);
  }
  const bool tight_body = body_height < 14 ||
      (body_height < 28 && status && *status && first && *first && l.items.footer < 28);
  if (l.width <= 72 && count >= 3 && body_height < 28 && status && *status) {
    head = status;
  } else if (!compact_registration && tight_body &&
      ((first && *first) || (status && *status) || (second && *second))) {
    size_t used = 0;
    for (const char *part : {first && *first ? first : title, status, second}) {
      if (!part || !*part)
        continue;
      const size_t space = sizeof(compact_header) - 1 - used;
      if (space <= 3)
        break;
      if (used) {
        memcpy(compact_header + used, " / ", 3);
        used += 3;
      }
      const size_t bytes = std::min(strlen(part), sizeof(compact_header) - 1 - used);
      memcpy(compact_header + used, part, bytes);
      used += bytes;
    }
    text_metrics::trim_invalid_tail(compact_header);
    head = compact_header;
  }
  const bool show_back = touch && (count == 0 || actions[count - 1].style != ActionStyle::Back);
  const auto back = touch_back_box(l, true);
  const int title_padding = !l.round() && l.height >= 180 ? 2 * padding : padding;
  const int leading = show_back ? back.width : 0;
  const int title_left = header.x + leading + title_padding;
  const int title_width = title_right - title_left - padding;
  const int header_height = l.items.header - 1;
  const int size = pin_micro_code ? 0 : heading_size(l, mono);
  const int code_width = pin_micro_code ? std::min(title_width, text_metrics::width(first)) : title_width;
  const char *label = pin_micro_code ? first : head;
  preview_element("title", title_left, l.y, code_width, header_height, label, size, colors.text);
  heading_in(b, title_left, l.y, code_width, header_height, label, colors.text,
             colors.background, size, !detail && (head == title || head == status));
  if (pin_micro_code && *registration_note) {
    const int note_width = title_width - code_width - 2 * padding;
    if (note_width >= 12)
      text_in(b, title_left + code_width + 2 * padding, l.y, note_width, header_height,
              registration_note, colors.muted);
  }
  if (touch) {
    if (show_back)
      draw_back_chevron(b, back);
    if (view_switch)
      draw_view_switch(b, menu, view_switch, type.caption);
    if (favorite) {
      const int size = mono ? 12 : type.caption;
      const int width = std::min(save.width - padding, styled_width(favorite, size));
      preview_element("favorite", save.x, save.y, save.width, save.height, favorite);
      heading_in(b, save.x + save.width - padding - width, save.y, width, save.height,
                 favorite, colors.accent, colors.accent, size > 12 ? size : 0, true);
    }
  }
  if (wide)
    b.DisplayRect(l.x + 2 * padding, l.y + type.title + 2 * padding - 1,
                  l.width - 4 * padding, 1, colors.line);
  const int cover = detail && !mono ? wide ? wide_cover : detail_cover(l, body) : 0;
  const int cover_top = wide ? l.y + type.title + 3 * type.gap : body_top + padding;
  const int ring_size = state_ring_size(type);
  const int text_height = styled_height(type.body) + styled_height(type.caption) + 3 * padding;
  const int ring = (progress >= 0 || (installing && b.AllowsTextAnimation())) && !mono &&
                       l.height > 90 &&
                       body.width >= ring_size + 2 * padding && body_height >= ring_size + text_height
                       ? ring_size : 0;
  if (cover)
    draw_app_icon(b, {body.x + 2 * padding, cover_top, cover, cover}, art);
  if (wide && !mono)
    heading_in(b, wide_name_left, cover_top, wide_name_width,
               type.title + 6, title, colors.text, colors.background,
               wide_name_size > 12 ? wide_name_size : 0);
  if (wide && mono)
    text_in(b, body.x + 2 * padding, cover_top, body.width / 2,
            type.title, title, colors.text);
  line_background = colors.background;
  if (ring) {
    const int top = body_top + (body_height - ring - text_height) / 2;
    const int ring_x = body.x + (body.width - ring) / 2;
    if (progress >= 0) {
      b.DisplayProgressRing(ring_x, top, ring, progress,
                            colors.accent, colors.line, colors.background);
    } else {
      activity = {ring_x, top, -1, colors.accent, colors.background, true, colors.line, ring};
      activity.draw(b, esp_timer_get_time());
    }
    const auto centered = [&](const char *text, int y, int height, uint16_t ink, int size) {
      centered_value(b, {body.x + padding, y, body.width - 2 * padding, height},
                     text, size, ink);
    };
    char phase[160]{};
    snprintf(phase, sizeof(phase), "%s", status ? status : "");
    if (progress >= 0) {
      char percent[8];
      snprintf(percent, sizeof(percent), "%d%%", std::clamp(progress, 0, 100));
      const size_t n = strlen(phase), tail = strlen(percent);
      if (n >= tail && !strcmp(phase + n - tail, percent))
        phase[n - tail - (n > tail && phase[n - tail - 1] == ' ')] = 0;
      centered(percent, top, ring, colors.text, type.caption);
    }
    const int copy_top = top + ring + 2 * padding;
    const int app_height = styled_height(type.body);
    centered(first, copy_top, app_height, colors.muted, type.body);
    centered(phase, copy_top + app_height + padding, styled_height(type.caption),
             colors.muted, type.caption);
  } else if (pin_code) {
    const int width = text_metrics::width(first);
    const int code_height = std::min(14, body_height);
    text_in(b, body.x + (body.width - width) / 2, body_top, width, code_height,
            first, colors.text);
    text_in(b, body.x + padding, body_top + code_height,
            body.width - 2 * padding, body_height - code_height,
            registration_note, colors.muted);
  } else if (body_height >= 28 && status && *status && !detail && !information &&
             (!first || !*first) && (!second || !*second)) {
    content_status(b, {body.x + padding, body_top, body.width - 2 * padding, body_height},
                   status, loading, colors, type);
  } else if (body_height >= 12) {
    const int left = body.x + copy_left_inset;
    const int width = copy_width;
    const bool has_status = head == title && status && *status;
    const int body_size = type.body;
    const int caption = type.caption;
    const int bar_height = progress >= 0 && body_height >= 52 ? 5 : 0;
    int status_height = has_status && (body_height >= 28 || !first || !*first)
        ? std::min(body_height, std::max(14, styled_height(caption))) : 0;
    if (status_height && !b.AllowsTextAnimation() && text_metrics::width(status) > width) {
      const int lines = int(text_metrics::page_count(status, width));
      const int reserve = (first && *first ? styled_height(body_size) : 0) + bar_height;
      status_height = std::max(status_height, std::min(lines * 14, body_height - reserve));
    }
    const int copy_height = std::max(0, body_height - status_height - bar_height);
    const int first_size = detail ? caption : registration ? registration_size : body_size;
    const int first_height = first && *first ?
        std::min(std::max(16, styled_height(first_size)), copy_height) : 0;
    const int copy_top = wide ? cover_top + type.title + padding : body_top + (detail ? padding : 0);
    const int registration_top = copy_top + std::max(0, (copy_height - first_height -
                                     path_height - padding) / 2);
    int metadata_height = first_height;
    if (information) {
      const int columns = info_columns(field_layout);
      const int rows = (info_count + columns - 1) / columns;
      const auto fields = info_area(field_layout, bottom - status_height - bar_height);
      const int row_gap = columns == 1 && info_count > 4
          ? std::clamp((fields.height - rows * styled_height(body_size)) / (rows - 1), padding, 2 * padding)
          : 2 * padding;
      const int column_gap = 3 * padding;
      const int natural_height = columns > 1 ? body_size + caption + 2 * padding
                                             : body_size + padding;
      const int row_height = std::max(12, std::min(natural_height,
          (fields.height - (rows - 1) * row_gap) / std::max(1, rows)));
      const int cell_width = (fields.width - (columns - 1) * column_gap) / columns;
      for (int i = 0; i < info_count; ++i) {
        const auto &field = information[i];
        const int x = fields.x + i % columns * (cell_width + column_gap);
        const int y = fields.y + i / columns * (row_height + row_gap);
        const int value_size = field.fit_value ? caption : body_size;
        const int value_limit = field.fit_value
            ? std::max(cell_width / 2, cell_width - styled_width(field.label, caption) - padding)
            : cell_width / 2;
        const int value_width = std::min(value_limit, styled_width(field.value, value_size));
        preview_element("information", x, y, cell_width, row_height, field.label);
        const bool stacked = columns > 1 && row_height >= 28;
        const int label_height = stacked ? std::clamp(row_height - styled_height(body_size),
                                                      12, styled_height(caption))
            : std::min(row_height + row_gap, std::max(row_height, styled_height(body_size)));
        heading_in(b, x, y, stacked ? cell_width : cell_width - value_width - padding, label_height,
                   field.label, colors.muted, colors.muted, caption > 12 ? caption : 0);
        heading_in(b, stacked ? x : x + cell_width - value_width, stacked ? y + label_height : y,
                   stacked ? cell_width : value_width, stacked ? row_height - label_height : label_height,
                   field.value, colors.text, colors.text, value_size > 12 ? value_size : 0);
      }
    } else {
      const int meta_left = left + (cover ? cover + (wide ? 2 : 1) * padding : 0);
      const auto link = reader ? detail_reader_box(l, std::max(1, count), first, mono, bottom_rail, reader) : Box{};
      if (first_height) {
        if (registration)
          centered_value(b, {body.x + padding, registration_top, body.width - 2 * padding, first_height},
                         first, first_size, colors.accent, true);
        else
          heading_in(b, meta_left, copy_top, reader ? link.x - meta_left : width - (meta_left - left),
                     first_height, first, colors.muted, colors.muted, first_size > 12 ? first_size : 0);
      }
      if (reader) {
        const auto control = link;
        metadata_height = std::max(metadata_height, control.height);
        preview_element("description-reader", control.x, control.y, control.width, control.height,
                        reader, type.caption, colors.accent, reader_focused);
        if (reader_focused)
          surface(b, control, colors.selected, colors.background, 4);
        const uint16_t ink = reader_focused && mono ? colors.background : colors.accent;
        line_background = reader_focused ? colors.selected : colors.background;
        heading_in(b, control.x + 2, control.y, control.width - 4, control.height,
                   reader, ink, ink, caption > 12 ? caption : 0, true);
        line_background = colors.background;
      }
    }
    const int size = detail || registration ? body_size : caption;
    const int line_height = std::max(styled_height(size), (size * 145 + 50) / 100);
    const int summary_top = registration && first_height ? registration_top + first_height + padding
        : wide ? cover_top + cover + 3 * padding
                                 : copy_top + std::max(cover, metadata_height) +
                                     (detail ? padding : 0);
    const int summary_height = copy_height - (summary_top - body_top);
    const auto advance = [size](uint32_t cp) {
      return size > 12 ? heading_font::advance(cp, size) : text_metrics::advance(cp);
    };
    for (int i = 0; second && *second && i * line_height + styled_height(size) <= summary_height; ++i) {
      char line[128]{};
      const auto *end = text_metrics::page_end(second, width, sizeof(line), advance);
      if (end == second) break;
      memcpy(line, second, end - second);
      second = end;
      const int y = summary_top + i * line_height;
      if (detail)
        heading_in(b, left, y, width, styled_height(size), line, colors.text, colors.text,
                   size > 12 ? size : 0);
      else
        centered_value(b, {left, y, width, styled_height(size)}, line, size, colors.muted, registration);
    }
    if (status_height) {
      const int top = bottom - status_height - bar_height;
      if (!b.AllowsTextAnimation() && text_metrics::width(status) > width)
        wrapped_in(b, left, top, width, status_height, status, colors.accent);
      else
        heading_in(b, left, top, width, status_height, status, colors.accent, colors.accent,
                   caption > 12 ? caption : 0);
    }
    if (bar_height) {
      b.DisplayRect(left, bottom - bar_height, width, 2, colors.line);
      b.DisplayRect(left, bottom - bar_height, width * std::clamp(progress, 0, 100) / 100,
                    2, colors.accent);
    }
  }
  bool prominent_used = false;
  for (int i = 0; i < count; ++i) {
    const bool prominent = selected < 0 && !reader_focused && !prominent_used &&
        (actions[i].style == ActionStyle::Primary || actions[i].style == ActionStyle::Cancel);
    draw_action(b, control_box(i), actions[i], i == selected,
                l.height <= 90, colors, prominent, action_caption);
    prominent_used |= prominent;
  }
  const bool footer_status = (count == 0 || l.round()) && footer_height >= 14 &&
                             l.height > 90 && !pin_code &&
                             head == title && status && *status && body_height < 28 &&
                             first && *first;
  if (footer_status) {
    const auto band = l.span(footer_top, 14);
    line_background = colors.background;
    text_in(b, band.x + padding, footer_top, band.width - 2 * padding, 14, status, colors.accent);
  }
  if (touch && !list_footer(l))
    draw_touch_footer(b, l, voice, type.caption);
  else if (column_hint) {
    draw_column_key_hint(b, l, colors, type.caption);
  } else if (key_footer && footer_height >= (footer_status ? 26 : 12)) {
    const auto *hint = navigation_hint(b, voice);
    line_background = colors.background;
    const int inset = footer_status ? 14 : 0;
    const auto band = l.span(footer_top + inset, footer_height - inset);
    preview_element("navigation-hint", band.x + 2, band.y, band.width - 4, band.height, hint);
    if (type.caption > 12 && styled_height(type.caption) <= band.height &&
        styled_width(hint, type.caption) <= band.width - 4)
      heading_in(b, band.x + 2, band.y, band.width - 4, band.height,
                 hint, colors.muted, colors.muted, type.caption);
    else if (b.AllowsTextAnimation())
      text_in(b, band.x + 2, band.y, band.width - 4, band.height,
              hint, colors.muted);
    else
      wrapped_in(b, band.x + 4, band.y, band.width - 8, band.height,
                 hint, colors.muted);
  }
  finish_text_frame();
  b.DisplayFlush();
}
inline void read_text(Board &b, const char *title, const char *value,
                      int offset, bool can_speak = true) {
  const auto l = layout(b);
  const auto colors = display_palette(b);
  const uint16_t bg = colors.background;
  const int body_height = l.height - l.items.header - l.items.footer;
  const auto body = l.span(l.y + l.items.header, body_height);
  const int padding = b.HasPointer() && touch_toolbar(l) ? 2 * l.spacing() : 4;
  const int body_width = body.width - 2 * padding;
  begin_text_frame();
  line_background = bg;
  b.DisplayClear(bg);
  if (l.items.header) {
    const auto header = l.span(l.y, l.items.header);
    const bool toolbar = b.HasPointer();
    const auto back = touch_back_box(l, true);
    const int leading = toolbar ? back.width : 0;
    preview_element("title", header.x + leading + 4, l.y, header.width - leading - 2 * padding,
                    l.items.header - 2, title, heading_size(l, b.MonochromeDisplay()), colors.text);
    heading_in(b, header.x + leading + 4, l.y, header.width - leading - 2 * padding, l.items.header - 2,
               title, colors.text, bg, heading_size(l, b.MonochromeDisplay()));
    if (toolbar)
      draw_back_chevron(b, back);
    b.DisplayRect(header.x, l.y + l.items.header - 2, header.width, 1,
                  colors.line);
  }
  offset = std::clamp(offset, 0, reading_limit(b, value, body_width));
  const int font = VerticalReader::line_height(l.type().body) <= body_height ? l.type().body : 12;
  vertical_reader.configure(b, body.x + padding, body.y, body_width,
                            body_height, value,
                            offset, bg, esp_timer_get_time(), font);
  vertical_reader.foreground = colors.text;
  vertical_reader.draw(b, esp_timer_get_time());
  const int bottom = l.y + l.height - l.items.footer;
  if (b.HasPointer()) {
    draw_touch_footer(b, l, can_speak, l.type().caption);
  } else {
    const char *hint = reading_hint(b, can_speak);
    const auto footer = l.span(bottom, l.items.footer);
    preview_element("back-key-hint", footer.x + 4, bottom, footer.width - 8, l.items.footer, hint, 12);
    if (b.AllowsTextAnimation())
      footer_in(b, footer.x + 4, bottom, footer.width - 8, l.items.footer, hint, colors.muted,
                bg);
    else
      wrapped_in(b, footer.x + 4, bottom, footer.width - 8, l.items.footer, hint, colors.muted);
  }
  finish_text_frame();
  b.DisplayFlush();
}
} // namespace base_ui
