#include "board_config.h"
#include "spi_board.hpp"
#include "voice/audio.hpp"

namespace {
const SpiBoardConfig kConfig{
    .type = BOARD_TYPE_STR,
    .width = BOARD_LCD_WIDTH,
    .height = BOARD_LCD_HEIGHT,
    .mosi = BOARD_DISPLAY_MOSI_GPIO,
    .sclk = BOARD_DISPLAY_CLK_GPIO,
    .cs = BOARD_DISPLAY_CS_GPIO,
    .dc = BOARD_DISPLAY_DC_GPIO,
    .reset = BOARD_DISPLAY_RST_GPIO,
    .backlight = BOARD_DISPLAY_BL_GPIO,
    .spi_mode = 0,
    .clock_hz = 20000000,
    .offset_x = 0,
    .offset_y = 0,
    .mirror_x = true,
    .mirror_y = false,
    .swap_xy = true,
    .invert = true,
    .bgr = false,
    .backlight_active_low = false,
    .action = BOARD_BTN_OK_GPIO,
    .up = BOARD_BTN_UP_GPIO,
    .down = BOARD_BTN_DOWN_GPIO,
    .primary_alias = BOARD_BTN_PRIMARY_ALIAS_GPIO,
};
}

class BreadS3St7789Square final : public SpiBoard {
public:
  BreadS3St7789Square() : SpiBoard(kConfig, esp_lcd_new_panel_st7789) {}

  bool VoiceAudioProfile(VoiceAudioConfig &config) const override {
    config = {};
    config.codec = VoiceAudioConfig::Codec::I2sDuplex;
    config.bclk = BOARD_AUDIO_BCLK_GPIO;
    config.ws = BOARD_AUDIO_WS_GPIO;
    config.dout = BOARD_AUDIO_DOUT_GPIO;
    config.din = BOARD_AUDIO_DIN_GPIO;
    return true;
  }
};
DECLARE_BOARD(BreadS3St7789Square)
