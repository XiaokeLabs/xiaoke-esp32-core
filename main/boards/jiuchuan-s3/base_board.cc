#include "voice/audio.hpp"
// 本板只保留 Base 所需的显示、触控/按键和供电。
#include "spi_board.hpp"
#include "esp_lcd_panel_gc9301.h"
#include "driver/rtc_io.h"
namespace {
const SpiBoardConfig kConfig{
 .type = "jiuchuan-s3",
 .width = 240,
 .height = 296,
 .mosi = 40,
 .sclk = 41,
 .cs = 9,
 .dc = 39,
 .reset = -1,
 .backlight = 46,
 .spi_mode = 3,
 .clock_hz = 80000000,
 .offset_x = 0,
 .offset_y = 0,
 .mirror_x = true,
 .mirror_y = false,
 .swap_xy = false,
 .invert = false,
 .bgr = true,
 .backlight_active_low = false,
 .action = 0,
 .up = 6,
 .down = 7,
 .back = -1,
 .quad_mode = false,
 .data1 = -1,
 .data2 = -1,
 .data3 = -1,
};
}
class HardwareBoard final : public SpiBoard {
public:
  bool VoiceAudioProfile(VoiceAudioConfig &c) const override {
    c = {VoiceAudioConfig::Codec::Es8311, 1, 2, 38, 14, 13, 12, 11, 42, 0x30, true};
    return true;
  }
 HardwareBoard() : SpiBoard(kConfig, esp_lcd_new_panel_gc9309na) {}
 bool ButtonRead(BoardButton button) override {
  return button == BoardButton::Left ? power_key_.Read(BoardButton::Ok)
                                    : SpiBoard::ButtonRead(button);
 }
protected:
 void InitializeInputs() override {
  SpiBoard::InitializeInputs();
  power_key_.Initialize();
 }
 void InitializePower() override {
  // 自保持电源使用本板 RTC IO；不启动小智的电池/聊天业务任务。
  ESP_ERROR_CHECK(rtc_gpio_init(GPIO_NUM_5));
  ESP_ERROR_CHECK(rtc_gpio_set_level(GPIO_NUM_5, 1));
  ESP_ERROR_CHECK(rtc_gpio_set_direction(GPIO_NUM_5, RTC_GPIO_MODE_OUTPUT_ONLY));
 }
private:
 NavigationInput power_key_{GPIO_NUM_3, -1, -1, true};
};
DECLARE_BOARD(HardwareBoard)
