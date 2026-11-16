import base64
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]


class CardArtworkTest(unittest.TestCase):
    def test_thumbnail_keeps_colors_in_both_framebuffers(self):
        bitmap = bytes([0, 248, 224, 7]) + bytes(28) + bytes([0x10] * 128)
        payload = base64.b64encode(bitmap).decode('ascii')
        with tempfile.TemporaryDirectory() as directory:
            scratch = Path(directory)
            source = scratch / 'card.cc'
            source.write_text(r'''
#include <cassert>
#include <string>
#include "board.h"
#include "card_icon.hpp"

class Screen final : public Board {
public:
  bool painted = false;
  void Initialize() override {}
  const char *name() const override { return "test"; }
  const char *type() const override { return "test"; }
  int DisplayWidth() const override { return 20; }
  int DisplayHeight() const override { return 20; }
  bool SupportsPartialFlush() const override { return true; }
  void FlushDisplay(const uint16_t *pixels) override { FlushDisplayRows(pixels, 0, 20); }
  void FlushDisplayRows(const uint16_t *pixels, int y, int count) override {
    if (y == 0) assert(pixels[0] == 0xffff);
    if (y <= 10 && y + count > 10) {
      assert(pixels[(10 - y) * 20 + 8] == (painted ? 0xf800 : 0xffff));
      assert(pixels[(10 - y) * 20 + 9] == (painted ? 0x07e0 : 0xffff));
    }
  }
};
Screen screen;
Board *create_board() { return &screen; }
bool Board::StartNetwork() { return false; }
bool Board::ConfigureNetwork() { return false; }
bool Board::NetworkConnected() const { return false; }
bool Board::SynchronizeClock() { return false; }

int main() {
  CardIcon icon;
  icon.parse(nullptr); assert(icon.state == CardIcon::Unspecified);
  icon.parse(""); assert(icon.state == CardIcon::Missing);
  icon.parse("@payload@"); assert(icon.state == CardIcon::Available);
  assert(icon.pixel(0,0) == 0xf800 && icon.pixel(1,0) == 0x07e0);
  screen.DisplayInit();
  screen.DisplayClear(0xffff);
  screen.painted = true;
  assert(screen.DisplayAppThumbnail(2, 2, 16, icon));
  assert(!screen.DisplayAppThumbnail(6, 2, 16, icon));
  screen.DisplayFlush();
  screen.DisplayClear(0xffff);
  screen.painted = false;
  screen.DisplayFlush();
  std::string malformed = "@payload@";
  malformed[6] = '-';
  icon.parse(malformed.c_str()); assert(icon.state == CardIcon::Unspecified);
}
'''.replace('@payload@', payload))
            common = ROOT / 'main/boards/common'
            command = [os.environ.get('CXX', 'c++'), '-std=c++17', '-DHOST_TEST', '-DXIAOKE_CARD_ARTWORK=1',
                       '-Ihost_test/preview_stubs', '-Ihost_test/stubs', '-Imain/ui', '-Imain/manifest',
                       '-I' + str(common), str(source), str(common / 'board.cc'), str(common / 'base_display.cpp'),
                       '-o', str(scratch / 'check')]
            subprocess.run(command, cwd=ROOT, check=True)
            for indexed in ('', '1'):
                env = os.environ.copy()
                env.pop('XIAOKE_PREVIEW_NO_PSRAM', None)
                if indexed:
                    env['XIAOKE_PREVIEW_NO_PSRAM'] = indexed
                subprocess.run([str(scratch / 'check')], env=env, check=True)
