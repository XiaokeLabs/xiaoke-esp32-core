"""Exercise the exact ST7789 four-key UI using the released renderer on the host."""
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from dataclasses import asdict, dataclass, replace
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
from device_style import rgb565 as reference_rgb565

APPLE = json.loads((ROOT / 'catalog/apple-style.json').read_text())
BOARD = "bread-compact-wifi-s3cam-st7789-240x240-4key"
WIDTH = HEIGHT = 240
KINDS = {"title", "text", "clip-text", "notice", "placeholder", "card", "icon", "control", "ring",
         "list-back", "list-network", "list-register", "list-transfer", "list-information", "confirm-dialog",
         "navigation-hint"}

# Independent expectations for positive, failure and edge routes. The expected
# Chinese UI is specified here, so a fixture cannot bless a wrong label.
EXPECTED = {
    "XIAOKE": ("小壳", "小智 AI", "贪吃蛇", "离线时钟"),
    "LAN install address and PIN page 2": ("IP", "PIN", "010203"),
    "Wi-Fi setup queued": ("等待打开配网，返回可取消",),
    "WIFI SETUP": ("192.168.4.1", "BOOT ×2 · 返回"),
    "Register device": ("123456", "返回"),
    "Registration checking with code": ("123456",),
    "Registration offline": ("未联网", "返回"),
    "Remove": ("保留应用", "确认移除"),
    "Replace app in place": ("返回", "更新应用"),
    "Installation binding changed": ("设备绑定已变更，请取消安装", "取消安装", "返回"),
    "Installation retry offline": ("未联网", "取消安装", "返回"),
    "Installation retry needs registration": ("未登记", "取消安装", "返回"),
    "Cancelling installation": ("正在取消安装", "返回"),
    "Installation paused": ("下载失败，请重试", "重试下载"),
    "Package verification failed": ("安装包校验失败", "重试下载"),
    "Package checksum mismatch": ("安装包摘要不匹配", "重试下载"),
    "Installation needs space": ("选择清理应用", "返回"),
    "Installed": ("已安装", "打开", "返回"),
    "Download": ("42%",),
    "Verify package": ("100%",),
    "Prepare storage": ("0%",),
    "Storage unavailable": ("存储不可用",),
    "Core update in progress": ("正在下载并校验", "取消安装", "返回"),
    "Core update paused": ("基座更新已暂停",),
}
LOCALE = json.loads((ROOT / "i18n/locales/zh-CN.json").read_text())
SHORT = {LOCALE["ui"][key]: value for key, value in LOCALE["ui_compact"].items()}
ABSENT = {
    "Cancelling installation": ("取消安装", "重试下载"),
    "Installation binding changed": ("重试下载", "打开"),
    "Installation restart during cancellation": ("重试下载", "打开"),
    "Installation retry offline": ("重试下载", "连接Wi-Fi"),
    "Installation retry needs registration": ("重试下载", "登记设备"),
    "Installed": ("取消安装", "重试下载"),
    "Registration offline": ("检查登记", "获取登记码", "连接Wi-Fi"),
    "Register device": ("检查登记", "获取登记码"),
}

@dataclass(frozen=True)
class Element:
    kind: str
    left: int
    top: int
    right: int
    bottom: int
    size: int
    color: int
    focus: int
    text: str

    @property
    def box(self):
        return self.left, self.top, self.right, self.bottom

    def inside(self, other):
        return (other.left <= self.left < self.right <= other.right
                and other.top <= self.top < self.bottom <= other.bottom)

    def onscreen(self):
        return 0 <= self.left < self.right <= WIDTH and 0 <= self.top < self.bottom <= HEIGHT

    @classmethod
    def parse(cls, line):
        kind, *values, label = line.split("\t", 8)
        return cls(kind, *map(int, values), label)

def rgb565(color):
    return ((color >> 11) * 255 // 31, (color >> 5 & 63) * 255 // 63, (color & 31) * 255 // 31)

def capture(output, theme, fixture, board_name=BOARD, scenes=()):
    process = subprocess.run(
        [sys.executable, str(ROOT / "scripts/render_ui_preview.py"), "--board", board_name,
         "--locale", "zh-CN", "--theme", theme, "--device-fixtures", fixture, "--no-sheets",
         "--elements", "--jobs", "2", "--output", str(output),
         *[value for scene in scenes for value in ("--scene", scene)]],
        cwd=ROOT, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=False,
    )
    if process.returncode:
        raise AssertionError(process.stdout)
    manifest = json.loads((output / "boards.json").read_text())
    profile, = manifest["profiles"]
    board, = profile["boards"]
    assert board["id"] == board_name and board["page_mode"] == "one"
    if board_name == BOARD:
        assert board["input"] == "boot-alias" and profile["display_config"][:4] == [240, 240, False, False]
    return profile["localized_scenes"]["zh-CN"], output / profile["profile"] / "zh-CN"

class St7789Acceptance(unittest.TestCase):
    def test_compact_core_update_keeps_stage_and_both_actions_visible(self):
        expected = {"Core update in progress": "下载校验",
                    "Core update power notice": "请保持供电",
                    "Core update apps kept": "保留应用",
                    "Core update pairing kept": "保留登记"}
        stages = {"Core update preparing": "准备存储 0%",
                  "Core update verifying": "校验 42%",
                  "Core update writing": "写入 100%"}
        scenes = (*[scene + suffix for scene in expected for suffix in ("", " focus 0", " focus 1")], *stages)
        boards = (("esp32-s3-rgb-matrix", "light", 64, 64),
                  ("esp32-s3-rgb-matrix", "dark", 64, 64),
                  ("bread-compact-wifi", "mono", 128, 32),
                  ("bread-compact-wifi-128x64", "mono", 128, 64))
        with TemporaryDirectory(prefix="xiaoke-compact-update-") as temporary, ThreadPoolExecutor(max_workers=2) as pool:
            base = Path(os.environ.get("XIAOKE_COMPACT_UPDATE_EVIDENCE_DIR", temporary))
            jobs = [pool.submit(capture, base / f"{board}-{theme}", theme,
                                "normal", board, scenes) for board, theme, _, _ in boards]
            for (board, theme, width, height), job in zip(boards, jobs):
                names, path = job.result()
                self.assertEqual(set(names), set(scenes))
                boxes = None
                for scene in scenes:
                    selected = int(scene.endswith(" focus 1"))
                    family = scene.rsplit(" focus ", 1)[0]
                    with self.subTest(board=board, theme=theme, scene=scene):
                        elements = list(map(Element.parse, (path / f"{scene}.tsv").read_text().splitlines()))
                        texts = [e for e in elements if e.kind in ("text", "clip-text")]
                        buttons = [e for e in elements if e.kind == "control"]
                        self.assertEqual([e.text for e in buttons], ["取消安装", "返回"])
                        self.assertEqual([e.focus for e in buttons], [int(i == selected) for i in range(2)])
                        self.assertIn((expected | stages)[family], "".join(e.text for e in texts))
                        self.assertFalse(any(e.kind == "clip-text" for e in texts))
                        self.assertEqual(any("%" in e.text for e in texts), family in stages)
                        self.assertFalse(any(e.kind == "ring" for e in elements))
                        for e in elements:
                            self.assertTrue(0 <= e.left < e.right <= width and 0 <= e.top < e.bottom <= height, e)
                        self.assertEqual((buttons[0].top, buttons[0].bottom), (buttons[1].top, buttons[1].bottom))
                        self.assertLessEqual(buttons[0].right, buttons[1].left)
                        if boxes is None:
                            boxes = [button.box for button in buttons]
                        self.assertEqual([button.box for button in buttons], boxes)
                        for button in buttons:
                            self.assertTrue(any(e.inside(button) for e in texts), button)
                        with Image.open(path / f"{scene}.png") as pixels:
                            self.assertEqual(pixels.size, (width, height))
                            if theme == "mono":
                                self.assertEqual(set(pixels.convert("RGB").getdata()), {(0, 0, 0), (255, 255, 255)})

    def test_exact_board_each_drawn_element_and_business_screens(self):
        settings = [(theme, fixture) for theme in ("light", "dark")
                    for fixture in ("normal", "missing-summary", "long-text")]
        evidence = os.environ.get("XIAOKE_240_EVIDENCE_DIR")
        with TemporaryDirectory(prefix="xiaoke-st7789-acceptance-") as temporary:
            base = Path(evidence or temporary)
            base.mkdir(parents=True, exist_ok=True)
            with ThreadPoolExecutor(max_workers=3) as pool:
                jobs = {key: pool.submit(capture, base / "-".join(key), *key) for key in settings}
                frames = {key: job.result() for key, job in jobs.items()}
            ledger = []
            for (theme, fixture), (names, directory) in frames.items():
                self.assertTrue(set(EXPECTED) <= set(names))
                self.assertNotIn("Mobile network", names)
                self.assertFalse({"Switch view", "System information", "Mine", "Latest"} & set(names))
                for scene in names:
                    with self.subTest(theme=theme, fixture=fixture, scene=scene):
                        image_path = directory / (scene + ".png")
                        trace = directory / (scene + ".tsv")
                        elements = list(map(Element.parse, trace.read_text().splitlines()))
                        with Image.open(image_path) as image:
                            self.check_frame(scene, fixture, image, elements)
                            if scene.startswith("Download focus "):
                                self.check_reference_actions(theme, fixture, scene, image, elements)
                        ledger.append({"theme": theme, "fixture": fixture, "scene": scene,
                                       "image_sha256": hashlib.sha256(image_path.read_bytes()).hexdigest(),
                                       "trace_sha256": hashlib.sha256(trace.read_bytes()).hexdigest(),
                                       "elements": [asdict(element) for element in elements]})

            if evidence:
                report = {
                    "board": BOARD, "evidence_level": "host renderer and framebuffer",
                    "coverage": {"frames": len(ledger), "elements": sum(len(row["elements"]) for row in ledger),
                                 "roles": dict(Counter(e["kind"] for row in ledger for e in row["elements"])),
                                 "fixtures": [list(key) for key in settings]},
                    "checks_per_element": {
                        "positive": "record actual displayed element and check its type, visible bounds and pixels",
                        "negative": "reject the same element with its complete box moved out of the panel",
                        "boundary": "accept the same extent flush with each valid panel edge and reject one pixel over",
                    },
                    "frames": ledger,
                }
                (base / "frame-cases.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")

    def check_frame(self, scene, fixture, image, elements):
        self.assertEqual(image.size, (WIDTH, HEIGHT))
        self.assertEqual(sum(e.kind == "title" for e in elements), 1)
        self.assertTrue(any(e.kind == "text" for e in elements))
        texts = [e for e in elements if e.kind == "text"]
        controls = [e for e in elements if e.kind == "control"]
        all_labels = {e.text for e in elements}
        if scene in ("XIAOKE", "My apps offline") and fixture == "normal":
            applications = {"小智 AI", "贪吃蛇", "离线时钟"}
            cards = [element for element in elements if element.kind == "card" and element.text in applications]
            self.assertEqual({element.text for element in cards}, applications)
            self.assertEqual({element.bottom - element.top for element in cards}, {40})
            self.assertEqual({(element.left, element.right) for element in cards}, {(8, 232)})
        for value in ABSENT.get(scene, ()):
            self.assertNotIn(value, {e.text for e in controls})
        for value in EXPECTED.get(scene, ()):
            if fixture == "normal" or scene not in ("XIAOKE", "LAN install address and PIN page 2"):
                self.assertIn(value, all_labels)
        for e in elements:
            self.assertIn(e.kind, KINDS)
            self.assertTrue(e.onscreen(), e)
            self.assertFalse(replace(e, left=-e.right, right=e.left - e.right).onscreen())
            edge = replace(e, left=WIDTH - (e.right - e.left), right=WIDTH)
            self.assertTrue(edge.onscreen())
            self.assertFalse(replace(edge, left=edge.left + 1, right=WIDTH + 1).onscreen())
            edge = replace(e, top=HEIGHT - (e.bottom - e.top), bottom=HEIGHT)
            self.assertTrue(edge.onscreen())
            self.assertFalse(replace(edge, top=edge.top + 1, bottom=HEIGHT + 1).onscreen())
            if e.kind == "text":
                # Read actual foreground ink. An allocated box alone does not
                # prove the font had a printable glyph in the frame.
                self.assertIn(rgb565(e.color), image.crop(e.box).getdata(), e)
            elif e.kind == "control":
                self.assertTrue(any(t.text in (e.text, SHORT.get(e.text)) and t.inside(e) for t in texts), e)
            elif e.kind in {"ring", "icon"}:
                colors = image.crop(e.box).getcolors(WIDTH * HEIGHT)
                self.assertGreater(len(colors), 1, e)
        self.assertLessEqual(sum(e.focus == 1 for e in controls), 1)
        for i, first in enumerate(controls):
            for second in controls[i + 1:]:
                if first.top == second.top:
                    self.assertEqual((first.bottom, first.size), (second.bottom, second.size))
                    self.assertLessEqual(first.right, second.left)
        if scene in {"Download", "Download focus 0", "Download focus 1"}:
            labels = [next(t for t in texts if t.text == c.text) for c in controls]
            self.assertEqual([label.text for label in labels], ["取消安装", "返回"])
            self.assertEqual(len({label.top for label in labels}), 1)
            ink_tops, ink_bottoms = [], []
            for control, label in zip(controls, labels):
                background = rgb565(control.color)
                for i in range(len(label.text)):
                    left = label.left + i * label.size
                    glyph = image.crop((left, label.top, left + label.size, label.bottom))
                    rows = [y for y in range(glyph.height)
                            if any(glyph.getpixel((x, y)) != background for x in range(glyph.width))]
                    self.assertTrue(rows, label.text[i])
                    ink_tops.append(rows[0])
                    ink_bottoms.append(rows[-1])
            self.assertLessEqual(max(ink_tops) - min(ink_tops), 1)
            self.assertEqual(len(set(ink_bottoms)), 1)
        if scene.startswith("Core update in progress"):
            self.assertNotIn("基座更新已暂停", all_labels)
            self.assertFalse(any(label.endswith("%") for label in all_labels))
            ring, = (e for e in elements if e.kind == 'ring')
            self.assertEqual(ring.left + ring.right, WIDTH)
            if scene[-1:] in {"0", "1"}:
                self.assertEqual([i for i, control in enumerate(controls) if control.focus == 1], [int(scene[-1])])
        if scene == "Core update paused":
            self.assertFalse(any(e.kind == 'ring' for e in elements))
        if scene == "XIAOKE":
            if fixture == "normal":
                caption = next(t for t in texts if t.text.startswith("语音聊天"))
                self.assertGreaterEqual(len(image.crop(caption.box).getcolors(32)), 4, caption)
            if fixture == "missing-summary":
                self.assertFalse(any("随时陪你聊一聊" in text.text for text in texts))
                self.assertIn("小智 AI", all_labels)
            elif fixture == "long-text":
                self.assertTrue(any(text.text.startswith("本地混排应用") for text in texts))
        if scene == "WIFI SETUP" and fixture == "long-text":
            self.assertIn("Xiaozhi-1234-5678-9023-4567-89012", all_labels)

    def check_reference_actions(self, theme, fixture, scene, image, elements):
        frame = next(row for row in APPLE['install_reference'][theme]['frames'] if row['scene'] == scene)
        palette = APPLE['palette'][theme]
        background = rgb565(reference_rgb565(palette['bg']))
        self.assertEqual(image.getpixel((0, 0)), background)
        actions = [e for e in elements if e.kind == 'control']
        self.assertEqual(len(actions), len(frame['controls']))
        for actual, expected in zip(actions, frame['controls']):
            # The specification routes the second action to the origin page.
            self.assertEqual((actual.text, list(actual.box), actual.size, actual.focus),
                             (expected['label'], expected['box'], expected['font'], int(expected['focused'])))
            fill = reference_rgb565(expected['fill'])
            self.assertEqual(actual.color, fill)
            self.assertEqual(image.getpixel((actual.left, actual.top)), background)
            self.assertEqual(image.getpixel((actual.left + 1, (actual.top + actual.bottom) // 2)),
                             rgb565(fill))
        ring, = (e for e in elements if e.kind == 'ring')
        self.assertEqual(ring.size, frame['progress'])
        self.assertEqual(ring.left + ring.right, image.width)
        texts = [e for e in elements if e.kind in ('text', 'clip-text')]
        caption, body, title = frame['text_sizes']
        if fixture == 'long-text':
            # The overflow rule uses the existing caption tier for the scrolling app name.
            name, = (e for e in texts if e.text.startswith('本地混排应用'))
            self.assertEqual((name.kind, name.size), ('clip-text', caption))
            self.assertEqual({e.size for e in texts}, {caption, title})
        else:
            self.assertEqual({e.size for e in texts}, {caption, body, title})
        self.assertEqual(sum(e.text == f"{frame['progress']}%" for e in texts), 1)

if __name__ == "__main__":
    unittest.main()
