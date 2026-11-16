"""Read the same screen-class boundaries the firmware uses."""
from pathlib import Path
import re

_HEADER = Path(__file__).resolve().parents[1] / 'main/ui/screen_profile.hpp'
_LIMITS = dict(re.findall(r'^#define XIAOKE_UI_((?:MEDIUM|LARGE)_(?:SHORT|LONG)_EDGE) (\d+)$',
                          _HEADER.read_text(), re.MULTILINE))


def screen_class(width, height):
    short_edge = min(width, height)
    if short_edge < int(_LIMITS['MEDIUM_SHORT_EDGE']) or max(width, height) < int(_LIMITS['MEDIUM_LONG_EDGE']):
        return 'small'
    return 'medium' if short_edge < int(_LIMITS['LARGE_SHORT_EDGE']) else 'large'


def page_mode(width, height, touch, single_key):
    return 'one' if screen_class(width, height) == 'small' or (single_key and not touch) else 'ten'
