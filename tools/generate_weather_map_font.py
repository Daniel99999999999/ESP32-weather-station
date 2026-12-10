#!/usr/bin/env python3
"""Pack the station's existing UI face for file-free text on the map screen."""

from pathlib import Path
import struct
from string import ascii_letters, digits


def main():
    root = Path(__file__).resolve().parents[1]
    source = (root / 'data/fonts/ui_18.vlw').read_bytes()
    count, _, _, _, ascent, _ = struct.unpack_from('>6I', source)
    wanted = set(range(32, 127)) | {ord(c) for c in '\u0104\u0105\u0106\u0107\u0118\u0119\u0141\u0142\u0143\u0144\u00d3\u00f3\u015a\u015b\u0179\u017a\u017b\u017c'}
    metrics, packed = [], bytearray()
    offset = 24 + count * 28
    for i in range(count):
        code, h, w, advance, dy, dx, _ = struct.unpack_from('>7i', source, 24 + 28 * i)
        bitmap = source[offset:offset + w * h]
        assert len(bitmap) == w * h
        offset += w * h
        if code not in wanted:
            continue
        assert 0 <= w <= 32 and 0 <= h <= 32 and 0 <= advance <= 32
        assert -128 <= dx < 128 and -128 <= dy < 128
        metrics.append((code, len(packed), w, h, advance, dx, dy))
        for step in range(0, len(bitmap), 4):
            packed.append(sum(((value * 3 + 127) // 255) << (6 - 2 * p)
                              for p, value in enumerate(bitmap[step:step + 4])))
    required = {ord(c) for c in ascii_letters + digits + './-+:?'} | {c for c in wanted if c > 127}
    assert set(m[0] for m in metrics) >= required
    lines = ['// Generated from data/fonts/ui_18.vlw by tools/generate_weather_map_font.py.',
             f'constexpr int MAP_FONT_ASCENT = {ascent};', 'static const MapGlyph MAP_GLYPHS[] PROGMEM = {']
    for record in sorted(metrics):
        lines.append('  {' + ', '.join(map(str, record)) + '},')
    lines += ['};', 'static const uint8_t MAP_GLYPH_ALPHA[] PROGMEM = {']
    for i in range(0, len(packed), 16):
        lines.append('  ' + ', '.join(f'0x{x:02x}' for x in packed[i:i + 16]) + ',')
    lines += ['};', '']
    (root / 'src/weather_map_font_data.h').write_text('\n'.join(lines), encoding='ascii')


if __name__ == '__main__':
    main()
