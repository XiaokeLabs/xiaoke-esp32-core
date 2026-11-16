#!/usr/bin/env python3
"""Select only the compiled UI language's reviewed glyphs into a build directory.

The complete existing Han ranges remain for dynamic market content. This is
script selection, not a subset of just the current translated UI strings.
No source OTF, Pillow, system font or network access is needed while building.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import zlib

from compress_base_font import encode, GROUP, ROW_CONTEXTS

ROOT = Path(__file__).resolve().parents[1]
LANGUAGES = ('en','zh-CN','ja','zh-TW','ko','de','fr','es','pt-BR','ru')
NATIVE_SIZES = (12, 14, 16, 18, 20, 22, 24, 28, 32)


def array(text, name):
    match = re.search(r'\b' + re.escape(name) + r'\[\]\s*=\s*\{(.*?)\};', text, re.S)
    if not match:
        raise ValueError('Missing font array: ' + name)
    return [int(n, 0) for n in re.findall(r'0x[0-9a-fA-F]+|\b\d+\b', match[1])]


def bitmap(root, header, symbol, metadata):
    data = bytes(array((root / 'main/ui/fonts' / header).read_text(), symbol))
    meta = json.loads((root / 'main/ui/fonts' / metadata).read_text())
    if len(data) != meta['bitmap_bytes'] or hashlib.sha256(data).hexdigest() != meta['bitmap_sha256']:
        raise ValueError('Reviewed font bitmap changed: ' + header)
    glyphs = {}
    offset = 0
    for first, last in meta['ranges']:
        for cp in range(first, last + 1):
            glyphs[cp] = data[offset:offset + 18]
            offset += 18
    if offset != len(data):
        raise ValueError('Font ranges do not match bitmap: ' + header)
    return glyphs, meta


def emit_array(name, kind, values):
    lines = [f'inline constexpr {kind} {name}[] = {{']
    lines += ['    ' + ','.join(hex(v) for v in values[i:i + 20]) + ',' for i in range(0, len(values), 20)]
    return [*lines, '};']


def ranges(codepoints):
    result = []
    for cp in sorted(codepoints):
        if result and cp == result[-1][1] + 1:
            result[-1][1] = cp
        else:
            result.append([cp, cp])
    return result


def locale_characters(root, language):
    locale = json.loads((root / 'i18n/locales' / (language + '.json')).read_text())
    return {ord(c) for group in ('device', 'ui', 'ui_compact') for text in locale.get(group, {}).values() for c in text if c.isprintable()}


def select_legacy(root, language):
    if language not in LANGUAGES:
        raise ValueError('Unsupported complete device UI language: ' + language)
    body, source = bitmap(root, 'cjk12.hpp', 'kCjk12', 'SOURCE.json')
    supplement, _ = bitmap(root, 'ui_supplement.hpp', 'kSupplement12', 'SUPPLEMENT.json')
    symbols, _ = bitmap(root, 'common_symbols.hpp', 'kCommonSymbols12', 'COMMON-SYMBOLS.json')
    # Punctuation and UI symbols are shared glyphs, not another language table.
    selected = {cp: value for cp, value in supplement.items() if 0x2010 <= cp <= 0x2027}
    selected.update({cp: value for cp, value in symbols.items()
                     if cp in (0xb7, 0x20ac, 0x2122) or 0x2190 <= cp <= 0x2193
                     or (language == 'en' and 0xa0 <= cp <= 0xff)})
    if language in ('zh-CN', 'ja'):
        selected.update({cp: value for cp, value in body.items()
                         if not 0xffa0 <= cp <= 0xffdf
                         and not 0x302e <= cp <= 0x302f
                         and (language == 'ja' or not (0x3031 <= cp <= 0x3035 or 0xff61 <= cp <= 0xff9f))})
    if language == 'ja':
        selected.update({cp: value for cp, value in supplement.items() if 0x3040 <= cp <= 0x30ff})
    assets = json.loads((root / 'main/ui/fonts/LANGUAGE-ASSETS.json').read_text())
    asset_header = (root / 'main/ui/fonts/language_assets12.hpp').read_text()
    groups = ['latin']
    if language in ('ru', 'ko', 'zh-TW'):
        groups.append(language.replace('-', '_'))
    for group in groups:
        info = assets['body'][group]
        data = bytes(array(asset_header, 'kLanguageAsset_' + group))
        if hashlib.sha256(data).hexdigest() != info['bitmap_sha256']:
            raise ValueError('Regional bitmap checksum mismatch: ' + group)
        offset = 0
        for first, last in info['ranges']:
            for cp in range(first, last + 1):
                if not (language == 'zh-TW' and (0x3031 <= cp <= 0x3035 or 0x302e <= cp <= 0x302f)):
                    selected[cp] = data[offset:offset + 18]
                offset += 18
    if language == 'zh-TW':
        source = dict(source, source_sha256=assets['sources']['tc']['source_sha256'])
    elif language == 'ko':
        source = dict(source, source_sha256=assets['sources']['ko']['source_sha256'])
    required = locale_characters(root, language)
    missing = sorted(cp for cp in required if cp >= 128 and cp not in selected)
    if missing:
        raise ValueError('Selected font does not cover locale: ' + ','.join(f'U+{cp:04X}' for cp in missing))
    return selected, source, required


def device_asset(font_dir, filename, expected):
    data = zlib.decompress((font_dir / 'device' / filename).read_bytes())
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError('Reviewed Noto bitmap changed: ' + filename)
    return data


def select(root, language, solid_body=False):
    if language not in LANGUAGES:
        raise ValueError('Unsupported complete device UI language: ' + language)
    font_dir = root / 'main/ui/fonts'
    meta = json.loads((font_dir / 'DEVICE-FONT-ASSETS.json').read_text())[language]
    if solid_body and 'compact_body_sha256' in meta:
        data = device_asset(font_dir, f'{language}-compact.bin', meta['compact_body_sha256'])
    else:
        data = device_asset(font_dir, f'{language}.bin', meta['body_sha256'])
    cps = [cp for first, last in meta['ranges'] for cp in range(first, last + 1)]
    if len(data) != len(cps) * 18:
        raise ValueError('Noto body ranges do not match bitmap')
    required = locale_characters(root, language)
    missing = required - set(cps)
    if missing:
        raise ValueError('Selected font does not cover locale: ' + ','.join(f'U+{cp:04X}' for cp in sorted(missing)))
    selected = {cp: data[i * 18:(i + 1) * 18] for i, cp in enumerate(cps)}
    return selected, meta, required


def heading(font_dir, language, limit, meta):
    lines = ['// Generated Noto UI heading atlas. SIL OFL 1.1.', '#pragma once',
             '#include <algorithm>', '#include <cstdint>', 'namespace device_font {',
             'struct Glyph { uint32_t offset; uint16_t codepoint, length; uint8_t width, top, bottom; };',
             'struct NativeGlyph { const Glyph *glyph; const uint8_t *data; };']
    result = {}
    for size in NATIVE_SIZES:
        if size > limit:
            break
        data = device_asset(font_dir, f'{language}-{size}.bin', meta['headings'][str(size)])
        offset, encoded, cps = 0, bytearray(), []
        lines.append(f'inline constexpr Glyph glyphs{size}[] = {{')
        while offset < len(data):
            cp, width, top, bottom, length = struct.unpack_from('<HBBBH', data, offset)
            offset += 7
            lines.append(f'    {{{len(encoded)}, {cp}, {length}, {width}, {top}, {bottom}}},')
            encoded.extend(data[offset:offset + length])
            offset += length
            cps.append(cp)
        if offset != len(data):
            raise ValueError(f'{language}: invalid native heading atlas')
        lines.append('};')
        lines.extend(emit_array(f'data{size}', 'uint8_t', encoded))
        result[size] = dict(glyphs=len(cps), codepoints=cps, bitmap_bytes=len(encoded),
                            bitmap_sha256=hashlib.sha256(encoded).hexdigest())
    lines.extend(['template <size_t N>',
                  'inline NativeGlyph lookup(const Glyph (&table)[N], const uint8_t *data, uint32_t cp) {',
                  '    const auto *end = table + N;',
                  '    const auto *it = std::lower_bound(table, end, cp,',
                  '        [](const Glyph &value, uint32_t codepoint) { return value.codepoint < codepoint; });',
                  '    return {it != end && it->codepoint == cp ? it : nullptr, data};',
                  '}',
                  'inline NativeGlyph native(int size, uint32_t cp) {'])
    for size in result:
        lines.append(f'    if (size == {size}) return lookup(glyphs{size}, data{size}, cp);')
    lines.extend(['    (void)size;', '    (void)cp;', '    return {nullptr, nullptr};', '}', '}', ''])
    return '\n'.join(lines), result


def generate(root, language, destination, compact=False, heading_size=0, solid_body=False):
    selected, source, required = select(root, language, solid_body)
    font_dir = root / 'main/ui/fonts'
    provenance = json.loads((font_dir / 'DEVICE-FONT-SOURCES.json').read_text())
    codepoints = sorted(selected)
    data = b''.join(selected[cp] for cp in codepoints)
    compact = compact and len(selected) > 512
    packed_rows = compact and language in ('ja', 'zh-TW', 'zh-CN')
    lines = ['// Build-local Noto glyph selection; SIL OFL 1.1.', '#pragma once',
             '#include <cstddef>', '#include <cstdint>', '#define XIAOKE_LANGUAGE_FONT_DATA 1',
             'namespace xiaoke_font {', 'inline constexpr uint32_t kLanguageRanges[][2] = {']
    selected_ranges = ranges(codepoints)
    lines += [f'    {{0x{first:x},0x{last:x}}},' for first, last in selected_ranges]
    lines.append('};')
    if compact:
        packed, offsets, rows, counts, first, base = encode(data, contextual=packed_rows)
        # Canonical codes for the selected atlas fit in 16 bits. Retain the
        # generic representation for any future atlas needing longer codes.
        first_width = 2 if packed_rows and max(first) <= 0xffff else 4
        if packed_rows:
            row_table = rows
            lines += ['#define XIAOKE_SPLIT_HUFFMAN_ROWS 1',
                      f'inline constexpr size_t kCompactCodeStride = {len(counts) // ROW_CONTEXTS};',
                      f'inline constexpr size_t kCompactRowCount = {len(rows)};']
            offset_table = [byte for value in offsets
                            for byte in (value & 255, value >> 8 & 255, value >> 16)]
        else:
            row_table = rows
            offset_table = offsets
        lines += [f'inline constexpr size_t kCompactGlyphs = {len(codepoints)};',
                  f'inline constexpr size_t kCompactGroup = {GROUP};']
        for name, kind, values in [('kCompactData', 'uint8_t', packed),
                                   ('kCompactOffsets', 'uint8_t' if packed_rows else 'uint32_t', offset_table),
                                   ('kCompactRows', 'uint8_t' if packed_rows else 'uint16_t', row_table),
                                   ('kCompactCount', 'uint16_t', counts),
                                   ('kCompactFirst', f'uint{8 * first_width}_t', first),
                                   ('kCompactBase', 'uint16_t', base)]:
            lines += emit_array(name, kind, values)
        lines += ['}', '#include "fonts/compact_font.hpp"', 'namespace xiaoke_font {']
        storage = (len(packed) + len(offset_table) * (1 if packed_rows else 4)
                   + len(row_table) * (1 if packed_rows else 2)
                   + len(counts) * 2 + len(first) * first_width + len(base) * 2)
    else:
        lines += emit_array('kLanguage12', 'uint8_t', data)
        storage = len(data)
    lines += ['inline const uint8_t *language_glyph(uint32_t cp, uint8_t (&decoded)[18]) {',
              '    (void)decoded;', '    size_t offset = 0;',
              '    for (const auto &range : kLanguageRanges) {',
              '        if (cp >= range[0] && cp <= range[1]) {']
    lines += (['            return compact_glyph(offset + cp - range[0], decoded) ? decoded : nullptr;'] if compact else
              ['            return kLanguage12 + (offset + cp - range[0]) * 18;'])
    lines += ['        }', '        offset += range[1] - range[0] + 1;', '    }', '    return nullptr;', '}', '}']
    atlas, heading_metadata = heading(font_dir, language, heading_size, source)
    destination = Path(destination)
    destination.mkdir(parents=True, exist_ok=True)
    files = {'ui_language_font.hpp': '\n'.join([*lines, '']), 'ui_language_heading.hpp': atlas}
    family_source = provenance['sources'].get(language, provenance['sources']['latin'])
    metadata = dict(schema_version=3, language=language, languages=[language], source_sha256=family_source['source_sha256'],
                    license=provenance['license'], ascii_license=provenance['license'], ascii_glyphs=95,
                    font_sources=provenance['sources'], font_family=provenance['family'],
                    native_coverage_levels=4, solid_cjk_body=solid_body and 'compact_body_sha256' in source,
                    ranges=selected_ranges, non_ascii_glyphs=sum(cp >= 128 for cp in codepoints),
                    bitmap_bytes=len(data), bitmap_sha256=hashlib.sha256(data).hexdigest(), storage_bytes=storage,
                    format='canonical-huffman-12bit-rows-v1' if compact else 'raw-12x12-1bit',
                    locale_printable_characters=len(required), locale_missing_glyphs=[],
                    dynamic_han_coverage_preserved=language in ('zh-CN', 'zh-TW', 'ja'), native_heading=heading_metadata)
    if packed_rows:
        metadata['huffman_symbol_storage_bits'] = 8
        metadata['huffman_contexts'] = ROW_CONTEXTS
        metadata['huffman_row_segments'] = [5, 7]
    metadata['generated_sha256'] = {name: hashlib.sha256(text.encode()).hexdigest() for name, text in files.items()}
    files['ui-language-font.json'] = json.dumps(metadata, ensure_ascii=False, indent=2) + '\n'
    for name, text in files.items():
        path = destination / name
        if not path.exists() or path.read_text() != text:
            path.write_text(text)
    return metadata


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=ROOT)
    parser.add_argument('--language', choices=LANGUAGES, required=True)
    parser.add_argument('--out-dir', type=Path, required=True)
    parser.add_argument('--compact', action='store_true')
    parser.add_argument('--solid-body', action='store_true', help='Use the 4 MB solid CJK raster.')
    parser.add_argument('--heading-size', type=int, choices=(0, *NATIVE_SIZES), default=0)
    args = parser.parse_args()
    result = generate(args.root, args.language, args.out_dir, args.compact, args.heading_size, args.solid_body)
    print(f"{args.language}: {result['non_ascii_glyphs']} non-ASCII glyphs, {result['storage_bytes']} body bytes")


if __name__ == '__main__':
    main()
