#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

// Bounded, durable at-least-once receipts. A device binding change discards the
// previous scope so an offline result cannot be attributed to another account.
namespace install_receipts {
struct Receipt {
  char event_id[65]{};
  char app_id[64]{};
  char version[32]{};
  char sha256[65]{};
  char board[128]{};
};
struct Queue {
  uint32_t version = 2;
  uint32_t count = 0;
  char scope[65]{};
  Receipt items[8]{};
  static bool hex64(const char *p) {
    for (size_t i = 0; i < 64; ++i)
      if (!((p[i] >= '0' && p[i] <= '9') ||
            (p[i] >= 'a' && p[i] <= 'f') ||
            (p[i] >= 'A' && p[i] <= 'F'))) return false;
    return p[64] == 0;
  }
  template <size_t N> static bool text(const char (&p)[N]) {
    return p[0] && std::memchr(p, 0, N);
  }
  bool valid() const {
    if (version != 2 || count > 8 || !hex64(scope)) return false;
    for (uint32_t i = 0; i < count; ++i) {
      const auto &r = items[i];
      if (!hex64(r.event_id) || !hex64(r.sha256) || !text(r.app_id) ||
          !text(r.version) || !text(r.board)) return false;
    }
    return true;
  }
  void bind(const char *token_scope) {
    if (!valid() || std::strcmp(scope, token_scope)) {
      *this = Queue{};
      std::memcpy(scope, token_scope, sizeof(scope));
    }
  }
  void pop() {
    if (!count) return;
    for (uint32_t i = 1; i < count; ++i) items[i - 1] = items[i];
    items[--count] = Receipt{};
  }
  void push(const Receipt &r) {
    if (count == 8) pop();
    items[count++] = r;
  }
  bool contains(const char *event) const {
    for (uint32_t i = 0; i < count; ++i)
      if (!std::strcmp(items[i].event_id, event)) return true;
    return false;
  }
};
} // namespace install_receipts
