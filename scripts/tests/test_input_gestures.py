"""Physical input gestures execute production logic with no SDK callbacks."""
import os,shlex,subprocess,tempfile,unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
class InputGestures(unittest.TestCase):
 def test_double_click_deadline_keeps_a_late_press_separate(self):
  with tempfile.TemporaryDirectory() as directory:
   path = Path(directory)
   source = path / 'deadline.cpp'
   source.write_text(r'''
#include "primary_click.hpp"
#include <cassert>
#include <initializer_list>
using base_ui::PrimaryAction;
using base_ui::PrimaryClick;

int main() {
    constexpr int64_t first_release = 100000;
    for (uint8_t first_source : {1, 2}) {
        for (int64_t gap : {349999, 350000}) {
            PrimaryClick click;
            assert(click.UpdateLevel(true, 1000, true, first_source) == PrimaryAction::None);
            assert(click.UpdateLevel(false, first_release) == PrimaryAction::None);
            assert(click.UpdateLevel(true, first_release + gap, true, first_source) == PrimaryAction::None);
            assert(click.UpdateLevel(false, first_release + gap + 40000) == PrimaryAction::Back);
            assert(click.UpdateLevel(false, first_release + gap + 500000) == PrimaryAction::None);
        }

        for (uint8_t next_source : {first_source, uint8_t(3 - first_source)}) {
            PrimaryClick click;
            constexpr int64_t second_press = first_release + 350001;
            assert(click.UpdateLevel(true, 1000, true, first_source) == PrimaryAction::None);
            assert(click.UpdateLevel(false, first_release) == PrimaryAction::None);
            assert(click.UpdateLevel(true, second_press, true, next_source) == PrimaryAction::Execute);
            assert(click.UpdateLevel(false, second_press + 40000) == PrimaryAction::None);
            assert(click.UpdateLevel(false, second_press + 389999) == PrimaryAction::None);
            assert(click.UpdateLevel(false, second_press + 390000) == PrimaryAction::Execute);
            assert(click.UpdateLevel(false, second_press + 500000) == PrimaryAction::None);
        }
    }

    PrimaryClick held;
    constexpr int64_t hold_start = first_release + 350001;
    held.UpdateLevel(true, 1000, true, 1);
    held.UpdateLevel(false, first_release);
    assert(held.UpdateLevel(true, hold_start, true, 2) == PrimaryAction::Execute);
    assert(held.UpdateLevel(true, hold_start + 599999, true, 2) == PrimaryAction::None);
    assert(held.UpdateLevel(true, hold_start + 600000, true, 2) == PrimaryAction::Hold);
    assert(held.UpdateLevel(false, hold_start + 650000) == PrimaryAction::None);
    assert(held.UpdateLevel(false, hold_start + 1000000) == PrimaryAction::None);

    // Board-specific triple-click must never execute either earlier click.
    for (bool third : {false, true}) {
        PrimaryClick click;
        const auto event = [&](bool down, int64_t at) {
            return click.UpdateLevel(down, at, true, 1, true);
        };
        assert(event(true, 100000) == PrimaryAction::None);
        assert(event(false, 150000) == PrimaryAction::None);
        assert(event(true, 250000) == PrimaryAction::None);
        assert(event(false, 300000) == PrimaryAction::None);
        assert(event(false, 649999) == PrimaryAction::None);
        if (third) {
            assert(event(true, 650000) == PrimaryAction::None);
            assert(event(false, 700000) == PrimaryAction::Triple);
            assert(event(false, 1100000) == PrimaryAction::None);
        } else {
            assert(event(false, 650000) == PrimaryAction::Back);
        }
    }

    for (int64_t duration : {599999, 600000, 600001}) {
        PrimaryClick click;
        assert(click.UpdateLevel(true, 1000, true, 1) == PrimaryAction::None);
        const auto release = 1000 + duration;
        const bool long_press = duration >= 600000;
        assert(click.UpdateLevel(false, release) ==
               (long_press ? PrimaryAction::Hold : PrimaryAction::None));
        assert(click.UpdateLevel(false, release + 350000) ==
               (long_press ? PrimaryAction::None : PrimaryAction::Execute));
    }
}
''')
   compiler = shlex.split(os.environ.get('CXX', 'c++'))
   binary = path / 'deadline'
   subprocess.run([*compiler, '-std=c++17', '-Wall', '-Wextra', '-Werror',
                   '-I' + str(ROOT / 'main/ui'), str(source), '-o', str(binary)], check=True)
   subprocess.run([str(binary)], check=True)

 def test_board_boot_alias_locks_gesture_to_first_key(self):
  with tempfile.TemporaryDirectory() as folder:
   p=Path(folder)
   (p/'driver').mkdir()
   (p/'driver/gpio.h').write_text(r'''
#pragma once
#include <cassert>
#include <cstdint>
using gpio_num_t=int;
constexpr int ESP_OK=0,ESP_ERR_INVALID_ARG=1,GPIO_MODE_INPUT=0;
constexpr int GPIO_PULLUP_DISABLE=0,GPIO_PULLUP_ENABLE=1,GPIO_PULLDOWN_DISABLE=0,GPIO_PULLDOWN_ENABLE=1;
#define ESP_ERROR_CHECK(x) assert((x)==ESP_OK)
#define GPIO_IS_VALID_GPIO(x) ((x)>=0 && (x)<64)
struct gpio_config_t{uint64_t pin_bit_mask;int mode,pull_up_en,pull_down_en;};
inline uint64_t configured=0, pressed=0;
inline int gpio_config(const gpio_config_t *c){configured|=c->pin_bit_mask;return ESP_OK;}
inline int gpio_get_level(int pin){return (pressed>>pin&1)==0;}
''')
   (p/'esp_timer.h').write_text('#pragma once\n#include <cstdint>\ninline int64_t now=0;\ninline int64_t esp_timer_get_time(){return now;}\n')
   (p/'alias.cpp').write_text(r'''
#include "navigation_input.hpp"
#include <cassert>
int main(){
 NavigationInput inputs(0,4,5,false,-1,false,14);
 inputs.Initialize();
 assert(configured==((1ULL<<0)|(1ULL<<4)|(1ULL<<5)|(1ULL<<14)));
 const auto stable=[&](uint64_t down){
  pressed=down;
  inputs.Read(BoardButton::Ok);
  now+=11000;
  return inputs.Read(BoardButton::Ok);
 };
 assert(stable(1ULL<<14));
 assert(inputs.PrimarySource()==2);
 assert(!inputs.Read(BoardButton::Back));
 assert(stable((1ULL<<14)|(1ULL<<0)));
 assert(!stable(1ULL<<0)); // The second key cannot extend the first key's press.
 assert(inputs.PrimarySource()==2);
 assert(inputs.Pressed(BoardButton::Ok));
 now+=700000;
 assert(!inputs.Read(BoardButton::Back));
 assert(!stable(0));
 assert(inputs.PrimarySource()==0);
 assert(!inputs.Pressed(BoardButton::Ok));
 assert(stable(1ULL<<14));
 now+=700000;
 assert(inputs.LongPress(BoardButton::Back,600));
 assert(!stable(0));
 assert(!inputs.Pressed(BoardButton::Ok));
 assert(stable(1ULL<<0));
 assert(inputs.PrimarySource()==1);
 assert(!stable(0));
 assert(inputs.Pressed(BoardButton::Ok));
}
''')
   compile_args=shlex.split(os.environ.get('CXX','c++'))
   subprocess.run([*compile_args,'-std=c++17','-Wall','-Wextra','-Werror','-I'+str(p),
                   '-I'+str(ROOT/'main/boards/common'),str(p/'alias.cpp'),'-o',str(p/'alias')],check=True)
   subprocess.run([str(p/'alias')],check=True)

 def test_single_double_hold_repeat_and_transition_guards(self):
  with tempfile.TemporaryDirectory()as folder:
   p=Path(folder);(p/'test.cpp').write_text(r'''
#include "primary_click.hpp"
#include <cassert>
using namespace base_ui;
int main(){
 PrimaryClick key;
 assert(key.UpdateLevel(true,0)==PrimaryAction::None);
 assert(key.UpdateLevel(false,100000)==PrimaryAction::None);
 assert(key.UpdateLevel(false,449999)==PrimaryAction::None);
 assert(key.UpdateLevel(false,450000)==PrimaryAction::Execute);
 assert(key.UpdateLevel(false,800000)==PrimaryAction::None);
 key.UpdateLevel(true,1000000);key.UpdateLevel(false,1100000);
 assert(key.UpdateLevel(true,1200000)==PrimaryAction::None);
 assert(key.UpdateLevel(false,1300000)==PrimaryAction::Back);
 assert(key.UpdateLevel(false,1800000)==PrimaryAction::None);
 key.UpdateLevel(true,2000000);key.UpdateLevel(false,2100000);key.UpdateLevel(true,2200000);
 assert(key.UpdateLevel(true,2800000)==PrimaryAction::Hold);
 assert(key.UpdateLevel(true,3800000)==PrimaryAction::None); // same hold cannot toggle off again
 assert(key.UpdateLevel(false,4000000)==PrimaryAction::None);
 assert(key.UpdateLevel(false,4500000)==PrimaryAction::None);
 key.UpdateLevel(true,5000000);assert(key.UpdateLevel(true,5600000)==PrimaryAction::Hold);key.Cancel();
 assert(key.UpdateLevel(true,6600000)==PrimaryAction::None);assert(key.UpdateLevel(false,6700000)==PrimaryAction::None);
 PrimaryClick alias;
 assert(alias.UpdateLevel(true,100000,true,1)==PrimaryAction::None);
 assert(alias.UpdateLevel(false,150000,true,1)==PrimaryAction::None);
 assert(alias.UpdateLevel(true,250000,true,2)==PrimaryAction::None);
 assert(alias.UpdateLevel(false,300000,true,2)==PrimaryAction::None);
 assert(alias.UpdateLevel(false,500000,true,2)==PrimaryAction::Execute);
 assert(alias.UpdateLevel(true,600000,true,2)==PrimaryAction::None);
 assert(alias.UpdateLevel(false,650000,true,2)==PrimaryAction::None);
 assert(alias.UpdateLevel(true,700000,true,2)==PrimaryAction::None);
 assert(alias.UpdateLevel(false,750000,true,2)==PrimaryAction::Back);
 assert(alias.UpdateLevel(false,1200000,true,2)==PrimaryAction::None);
 PrimaryClick four;four.UpdateLevel(true,0,false);assert(four.UpdateLevel(false,100000,false)==PrimaryAction::Execute);
 TouchPrimary touch;PrimaryClick shared;
 const auto sample=[&](bool valid,bool down,bool inside,int64_t now){
  const auto event=touch.Update(valid,down,inside);
  if(event.cancelled)shared.DiscardPress();
  return shared.UpdateLevel(touch.Down(),now);
 };
 assert(sample(true,true,true,0)==PrimaryAction::None);
 assert(sample(true,false,false,30000)==PrimaryAction::None);
 assert(sample(true,true,true,43000)==PrimaryAction::None);
 assert(sample(true,false,false,70000)==PrimaryAction::Back);
 assert(sample(true,true,false,500000)==PrimaryAction::None);
 assert(sample(true,true,true,600000)==PrimaryAction::None);
 assert(sample(true,false,false,700000)==PrimaryAction::None);
 assert(sample(true,true,true,800000)==PrimaryAction::None);
 assert(sample(true,true,false,900000)==PrimaryAction::None);
 assert(sample(true,true,true,1500000)==PrimaryAction::None);
 assert(sample(true,false,false,1600000)==PrimaryAction::None);
 assert(sample(true,true,true,1700000)==PrimaryAction::None);
 assert(sample(false,false,false,1800000)==PrimaryAction::None);
 assert(sample(true,false,false,2200000)==PrimaryAction::None);
 assert(sample(true,true,true,2300000)==PrimaryAction::None);
 assert(sample(true,true,true,2900000)==PrimaryAction::Hold);
 assert(sample(true,false,false,3000000)==PrimaryAction::None);
 assert(sample(true,true,true,3200000)==PrimaryAction::None);
 assert(sample(true,false,false,3240000)==PrimaryAction::None);
 assert(sample(true,false,false,3590000)==PrimaryAction::Execute);
 DirectionPress direction;assert(direction.Update(true,true,0)==DirectionAction::None);
 assert(direction.Update(true,true,599999)==DirectionAction::None);
 assert(direction.Update(true,true,600000)==DirectionAction::Page);
 assert(direction.Update(true,true,1700000)==DirectionAction::None);
 assert(direction.Update(false,false,1800000)==DirectionAction::None);
 direction.Update(true,true,2000000);assert(direction.Update(false,false,2100000)==DirectionAction::Step);
 assert(direction.Update(false,true,2200000)==DirectionAction::Step);
 DirectionRepeat repeat;assert(repeat.Update(true,true,0));assert(!repeat.Update(true,true,100000));
 assert(!repeat.Update(true,true,419999));assert(repeat.Update(true,false,420000));
 assert(!repeat.Update(true,true,500000));assert(repeat.Update(true,false,530000));
 assert(!repeat.Update(false,true,600000));assert(repeat.Update(false,true,700000)); // legacy edge-only driver
}
''');subprocess.run(shlex.split(os.environ.get('CXX','c++'))+['-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(ROOT/'main/ui'),str(p/'test.cpp'),'-o',str(p/'test')],check=True);subprocess.run([str(p/'test')],check=True)
