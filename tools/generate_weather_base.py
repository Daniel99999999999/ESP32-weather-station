#!/usr/bin/env python3
"""Build a small, quantized XYZ z=7 basemap from Natural Earth v5.1.2."""

import json
import math
import struct
import unicodedata
import zlib
from pathlib import Path
from urllib.request import urlopen

ORIGIN = 'https://raw.githubusercontent.com/nvkelso/natural-earth-vector/v5.1.2/geojson/'
LAYERS = ('ne_110m_admin_0_boundary_lines_land', 'ne_110m_coastline', 'ne_50m_lakes',
          'ne_10m_populated_places_simple')

STATIONS = (('Kielce', 20.6286, 50.8661), ('Rauen', 14.005719, 52.345587),
            ('Tarnowskie G\u00f3ry', 18.8615, 50.4455))
ASSET_REVISION = 1

# Match the pinned source by nameascii; display Polish names independently.
PLACE_LABELS_PL = {
    'Berlin': 'Berlin', 'Warsaw': 'Warszawa', 'Prague': 'Praga',
    'Vienna': 'Wiede\u0144', 'Bratislava': 'Bratys\u0142awa', 'Budapest': 'Budapeszt',
    'Munich': 'Monachium', 'Hamburg': 'Hamburg', 'Copenhagen': 'Kopenhaga',
    'Wroclaw': 'Wroc\u0142aw', 'Krakow': 'Krak\u00f3w', 'Poznan': 'Pozna\u0144',
    'Lodz': '\u0141\u00f3d\u017a', 'Leipzig': 'Lipsk',
    'Dresden': 'Drezno', 'Zurich': 'Zurych', 'Gdansk': 'Gda\u0144sk',
    'Ljubljana': 'Lublana', 'Zagreb': 'Zagrzeb', 'Vilnius': 'Wilno',
    'Lviv': 'Lw\u00f3w', 'Paris': 'Pary\u017c', 'Stockholm': 'Sztokholm', 'Oslo': 'Oslo',
    'Potsdam': 'Poczdam', 'Magdeburg': 'Magdeburg', 'Szczecin': 'Szczecin',
    'Zielona Gora': 'Zielona G\u00f3ra', 'Bydgoszcz': 'Bydgoszcz',
    'Opole': 'Opole', 'Katowice': 'Katowice', 'Lublin': 'Lublin',
}


def get(layer, directory):
    filename = directory / (layer + '.geojson')
    if not filename.exists():
        with urlopen(ORIGIN + filename.name, timeout=40) as response:
            filename.write_bytes(response.read())
    return json.loads(filename.read_text(encoding='utf-8'))['features']


def project(lon, lat, zoom=7):
    lat = math.radians(max(-85.0511, min(85.0511, lat)))
    world = 256 << zoom
    return (round((lon + 180) * world / 360), round((1 - math.asinh(math.tan(lat)) / math.pi) * world / 2))


def simplify(points, tolerance):
    first, last = points[0], points[-1]
    dx, dy = last[0] - first[0], last[1] - first[1]
    length = dx * dx + dy * dy
    best, split = tolerance * tolerance, 0
    for i, (x, y) in enumerate(points[1:-1], 1):
        ax, ay = x - first[0], y - first[1]
        t = min(1, max(0, (ax * dx + ay * dy) / length)) if length else 0
        error = (ax - t * dx) ** 2 + (ay - t * dy) ** 2
        if error > best:
            best, split = error, i
    return (simplify(points[:split + 1], tolerance)[:-1] + simplify(points[split:], tolerance)
            if split else [first, last])


def intersects(line):
    return (min(x for x, _ in line) <= 31 and max(x for x, _ in line) >= -6 and
            min(y for _, y in line) <= 62 and max(y for _, y in line) >= 38)


def main():
    root = Path(__file__).resolve().parents[1]
    downloads = root / '.pio' / 'natural-earth'
    downloads.mkdir(parents=True, exist_ok=True)
    entries = [get(layer, downloads) for layer in LAYERS]
    lines = ['// Generated from Natural Earth v5.1.2 by tools/generate_weather_base.py.',
             '// Public domain. XYZ at zoom 7, origin at the north-west.',
             '#if defined(WEATHER_MAPS_BENCH)',
             f'constexpr uint32_t BASE_ASSET_REVISION = {ASSET_REVISION};',
             'static const BaseLine BASE_LINES[] PROGMEM = {']
    geometry = bytearray()
    for kind, features in enumerate(entries[:3]):
        for feature in features:
            geo = feature['geometry']
            if geo['type'] == 'LineString':
                paths = [geo['coordinates']]
            elif geo['type'] == 'MultiLineString' or geo['type'] == 'Polygon':
                paths = geo['coordinates']
            elif geo['type'] == 'MultiPolygon':
                paths = [path for polygon in geo['coordinates'] for path in polygon]
            else:
                continue
            for path in paths:
                if len(path) < 2 or not intersects(path):
                    continue
                if kind == 2 and max(x for x, _ in path)-min(x for x, _ in path) < 0.25:
                    continue
                pixels = simplify([project(*p) for p in path], 4.0 if kind < 2 else 3.0)
                for a, b in zip(pixels, pixels[1:]):
                    # Keep off-screen lake edges for the scanline parity calculation.
                    if a != b and (kind == 2 or (min(a[0], b[0]) <= 19210 and max(a[0], b[0]) >= 15830
                                                  and min(a[1], b[1]) <= 12650 and max(a[1], b[1]) >= 9110)):
                        if a[1] > b[1]:
                            a, b = b, a
                        lines.append(f'  {{{a[0]}, {a[1]}, {b[0]}, {b[1]}, {kind}}},')
                        geometry.extend(struct.pack('<4HBB', *a, *b, kind, 0))
    lines.extend(['};', '#endif', 'static const BasePlace BASE_PLACES[] PROGMEM = {'])
    aliases = {'Warszawa': 'Warsaw', 'Kobenhavn': 'Copenhagen', 'Wrocaw': 'Wroclaw',
               'odz': 'Lodz', 'Lvov': 'Lviv', 'Lwow': 'Lviv'}
    seen = set()
    for entry in entries[3]:
        p = entry['properties']
        name = p.get('nameascii') or p.get('NAMEASCII') or p.get('name') or p.get('NAME') or ''
        name = unicodedata.normalize('NFKD', name).encode('ascii', 'ignore').decode('ascii')
        name = aliases.get(name, name)
        label = PLACE_LABELS_PL.get(name)
        if label and name not in seen and entry['geometry']['type'] == 'Point':
            x, y = project(*entry['geometry']['coordinates'])
            lines.append(f'  {{{x}, {y}, {json.dumps(label, ensure_ascii=True)}}},')
            seen.add(name)
    required = {'Warsaw', 'Krakow', 'Wroclaw', 'Lodz', 'Prague', 'Vienna', 'Dresden',
                'Leipzig', 'Munich', 'Vilnius', 'Bratislava', 'Copenhagen', 'Budapest'}
    if missing := required - seen:
        raise ValueError(f'City labels missing from source: {sorted(missing)}')
    lines.extend(['};', 'static const uint16_t STATION_PIXELS[][3][2] PROGMEM = {'])
    for _, lon, lat in STATIONS:
        positions = ', '.join(f'{{{x}, {y}}}' for x, y in (project(lon, lat, z) for z in range(5, 8)))
        lines.append('  {' + positions + '},')
    lines.extend(['};', 'static const char *const STATION_NAMES[] PROGMEM = {'])
    lines.extend(f'  {json.dumps(name, ensure_ascii=True)},' for name, _, _ in STATIONS)
    lines.append('};')
    (root / 'src' / 'weather_base_data.h').write_text('\n'.join(lines) + '\n', encoding='ascii')
    output = root / 'assets' / 'weather_maps' / 'europe.wxgeo'
    output.parent.mkdir(parents=True, exist_ok=True)
    count = len(geometry) // 10
    assert 0 < count <= 2048
    header = struct.pack('<4sHBBIII', b'WXG1', 1, 7, 10, count, ASSET_REVISION, zlib.crc32(geometry))
    output.write_bytes(header + geometry)


if __name__ == '__main__':
    main()
