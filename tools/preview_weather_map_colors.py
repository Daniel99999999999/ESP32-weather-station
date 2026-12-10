"""Compare map colors using the station's geometry, without changing its firmware."""

import argparse
import datetime as dt
import io
import json
import math
import os
from pathlib import Path
import re
import struct
from urllib.request import Request, urlopen
import zlib

from PIL import Image, ImageDraw, ImageFont


ROOT = Path(__file__).resolve().parents[1]
HOST = "https://api.librewxr.net"
WIDTH, HEIGHT, ZOOM = 320, 288, 6
ZOOM_SHIFT = 7 - ZOOM
PALETTES = (2, 12)


def rgb565(value):
    channels, maxima = (value >> 11, (value >> 5) & 63, value & 31), (31, 63, 31)
    return tuple(round(255 * c / m) for c, m in zip(channels, maxima))


THEMES = (
    tuple(rgb565(value) for value in (0x2108, 0x098B, 0x93ED, 0x4E3B)),
    ("#303731", "#243D46", "#8C9383", "#547176"),
)
SYNTHETIC_COLORS = (
    ((30, 95, 190), (53, 146, 230), (107, 195, 249), (188, 228, 255), (221, 100, 146)),
    ((21, 107, 45), (54, 166, 68), (229, 207, 54), (240, 136, 40), (211, 52, 69)),
)


def station_data():
    source = (ROOT / "src/weather_base_data.h").read_text(encoding="utf-8")
    names = re.search(r"STATION_NAMES.*?=\s*\{(.*?)\};", source, re.S)[1]
    stations = re.search(r"STATION_PIXELS.*?=\s*\{(.*?)\};", source, re.S)[1]
    centers = [tuple(map(int, coords)) for coords in re.findall(r"\{(\d+), (\d+)\}", stations)]
    places = re.search(r"BASE_PLACES.*?=\s*\{(.*?)\};", source, re.S)[1]
    labels = [(int(x), int(y), json.loads(name))
              for x, y, name in re.findall(r'\{(\d+), (\d+), ("[^"]+")\}', places)]
    return dict(zip(json.loads("[" + names.strip().rstrip(",") + "]"), centers[1::3])), labels


def geometry():
    blob = (ROOT / "assets/weather_maps/europe.wxgeo").read_bytes()
    magic, version, zoom, stride, count, revision, crc = struct.unpack_from("<4sHBBIII", blob)
    payload = blob[20:]
    if (magic, version, zoom, stride) != (b"WXG1", 1, 7, 10) or not revision:
        raise ValueError("Invalid WXG1 format")
    if len(payload) != stride * count or zlib.crc32(payload) != crc:
        raise ValueError("Invalid WXG1 payload")
    return [
        (x1 >> ZOOM_SHIFT, y1 >> ZOOM_SHIFT, x2 >> ZOOM_SHIFT, y2 >> ZOOM_SHIFT, style)
        for x1, y1, x2, y2, style, _ in struct.iter_unpack("<HHHHBB", payload)
    ]


def basemap(edges, origin, theme):
    land, water, border, shore = theme
    ox, oy = origin
    image = Image.new("RGB", (WIDTH, HEIGHT), land)
    draw = ImageDraw.Draw(image)
    lake_edges = [edge for edge in edges if edge[4] == 2 and edge[1] < oy + HEIGHT and edge[3] > oy]
    for y in range(HEIGHT):
        crossings = sorted(
            max(0, min(WIDTH, x1 + int((oy + y - y1) * (x2 - x1) / (y2 - y1)) - ox))
            for x1, y1, x2, y2, _ in lake_edges if y1 <= oy + y < y2
        )
        for left, right in zip(crossings[::2], crossings[1::2]):
            if left < right:
                draw.line((left, y, right - 1, y), fill=water)
    for x1, y1, x2, y2, style in edges:
        if style != 2 and y1 < oy + HEIGHT and y2 >= oy:
            draw.line((x1 - ox, y1 - oy, x2 - ox, y2 - oy), fill=shore if style else border)
    return image.convert("RGBA")


def get(url, limit):
    request = Request(url, headers={"User-Agent": "ESP32-Weather-Station-Desktop-Preview/1.0"})
    with urlopen(request, timeout=12) as response:
        if response.url != url:
            raise ValueError("Unexpected redirect")
        data = response.read(limit + 1)
        if len(data) > limit:
            raise ValueError("Response exceeds preview size limit")
        return data, response.headers


def radar_frame():
    data, _ = get(HOST + "/public/weather-maps.json", 65536)
    radar = json.loads(data)["radar"]
    if not set(PALETTES) <= {scheme["id"] for scheme in radar["colorSchemes"]}:
        raise ValueError("The live manifest does not advertise both palettes")
    latest = radar["past"][-1]
    if not re.fullmatch(r"/v2/radar/\d+", latest["path"]):
        raise ValueError("Unsupported tile route")
    return latest


def radar_view(frame, origin, palette):
    ox, oy = origin
    layer = Image.new("RGBA", (WIDTH, HEIGHT))
    for y in range(oy // 256, (oy + HEIGHT - 1) // 256 + 1):
        for x in range(ox // 256, (ox + WIDTH - 1) // 256 + 1):
            route = f"{frame['path']}/256/{ZOOM}/{x}/{y}/{palette}/0_0.png"
            data, headers = get(HOST + route, 65536)
            if headers["X-Frame-Timestamp"] != str(frame["time"]):
                raise ValueError("A tile does not match the selected frame")
            with Image.open(io.BytesIO(data), formats=["PNG"]) as tile:
                if tile.size != (256, 256):
                    raise ValueError("Unexpected tile size")
                layer.paste(tile.convert("RGBA"), (x * 256 - ox, y * 256 - oy))
    return layer


def synthetic_layer(colors=None):
    image = Image.new("RGBA", (WIDTH, HEIGHT))
    pixels = []
    for y in range(HEIGHT):
        for x in range(WIDTH):
            across = (x - 130 - 0.62 * (y - 144)) / 106
            belt = math.exp(-across**2 - ((y - 125) / 170)**2)
            cell = math.exp(-((x - 150) / 43)**2 - ((y - 158) / 28)**2)
            texture = 0.10 * math.sin(x / 8 + y / 15) * math.cos(y / 10 - x / 21)
            value = max(0, min(1, (0.75 * belt + 0.44 * cell + texture - 0.24) / 0.9))
            if colors is None:
                pixels.append((245, 245, 250, round(value * 255)))
            else:
                level = min(len(colors) - 1, int(value * len(colors)))
                pixels.append((*colors[level], min(225, round(value * 620))))
    image.putdata(pixels)
    return image


def font(size):
    for choice in (
        Path(os.getenv("WINDIR", "C:/Windows")) / "Fonts/bahnschrift.ttf",
        Path("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"),
    ):
        if choice.is_file():
            return ImageFont.truetype(str(choice), size)
    return ImageFont.load_default(size=size)


def map_image(base, layer, origin, city, places):
    image = Image.alpha_composite(base, layer)
    draw = ImageDraw.Draw(image)
    ox, oy = origin
    place_font = font(12)
    placed = [(WIDTH // 2, HEIGHT // 2)]
    for fx, fy, name in places:
        x, y = (fx >> ZOOM_SHIFT) - ox, (fy >> ZOOM_SHIFT) - oy
        if 5 <= x < WIDTH - 5 and 10 <= y < HEIGHT - 10:
            if any(abs(x - px) < 70 and abs(y - py) < 15 for px, py in placed):
                continue
            draw.ellipse((x - 1, y - 1, x + 1, y + 1), fill="#E0E7DF")
            anchor, shift = ("lm", 5) if x + place_font.getlength(name) + 6 < WIDTH else ("rm", -5)
            draw.text((x + shift, y), name, font=place_font, anchor=anchor,
                      fill="#E0E7DF", stroke_width=1, stroke_fill="#17201D")
            placed.append((x, y))
    x, y = placed[0]
    draw.ellipse((x - 5, y - 5, x + 5, y + 5), fill="#17201D", outline="#F1DB78", width=2)
    draw.ellipse((x - 1, y - 1, x + 1, y + 1), fill="#F1DB78")
    draw.text((x + 9, y), city, font=font(14), anchor="lm", fill="#F1DB78",
              stroke_width=1, stroke_fill="#17201D")
    return image


def sheet(title, subtitle, note, rows, bases, origin, city, places):
    padding, gap, header, row_height = 24, 16, 113, 338
    image = Image.new("RGB", (2 * padding + 2 * WIDTH + gap, header + row_height * len(rows) + 29), "#151B19")
    draw = ImageDraw.Draw(image)
    draw.text((padding, 17), "ESP32   /   POR\u00d3WNANIE A/B", fill="#B5CD83", font=font(12))
    draw.text((padding, 34), title, fill="#F0F1E8", font=font(30))
    draw.text((padding, 74), subtitle, fill="#BCC6B9", font=font(14))
    for i, (row_name, layer) in enumerate(rows):
        top = header + i * row_height
        draw.text((padding, top - 4), row_name, fill="#B5CD83", font=font(13))
        for j, (name, base) in enumerate(zip(("Obecny podk\u0142ad", "Grafitowy podk\u0142ad"), bases)):
            left = padding + j * (WIDTH + gap)
            pos = (left, top + 39)
            draw.text((left, top + 14), name, fill="#F0F1E8", font=font(16))
            image.paste(map_image(base, layer, origin, city, places).convert("RGB"), pos)
            draw.rectangle((pos[0] - 1, pos[1] - 1, pos[0] + WIDTH, pos[1] + HEIGHT), outline="#515C52")
    draw.text((padding, image.height - 25), note, fill="#BCC6B9", font=font(11))
    return image


def main():
    stations, places = station_data()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--city", choices=stations, default="Kielce")
    parser.add_argument("--synthetic", action="store_true", help="Do not make any network requests")
    parser.add_argument("--output", type=Path, default=ROOT / ".pio/weather-map-preview")
    args = parser.parse_args()
    cx, cy = stations[args.city]
    origin = (cx - WIDTH // 2, cy - HEIGHT // 2)
    edges = geometry()
    bases = [basemap(edges, origin, theme) for theme in THEMES]
    if args.synthetic:
        layers = [synthetic_layer(colors) for colors in SYNTHETIC_COLORS]
        source = "Dane syntetyczne. Ilustracja gamy, nie paleta ani odczyt dostawcy."
        stamp = "pr\u00f3bka syntetyczna"
        row_names = ("Przyk\u0142adowa gama niebieska", "Przyk\u0142adowa gama od zieleni do czerwieni")
    else:
        frame = radar_frame()
        layers = [radar_view(frame, origin, palette) for palette in PALETTES]
        stamp = dt.datetime.fromtimestamp(frame["time"], dt.timezone.utc).strftime("%d.%m.%Y %H:%M UTC")
        source = "LibreWXR / OPERA, NOAA, Radar-DPC (librewxr.net)  |  Geografia: Natural Earth"
        row_names = ("02  /  Universal Blue", "12  /  33/40 Max Storm")
    args.output.mkdir(parents=True, exist_ok=True)
    viewport = f"{args.city}  /  Z{ZOOM}  /  320 x 288 px  /  "
    sheet("Radar: to samo echo na cztery sposoby", viewport + stamp, source,
          list(zip(row_names, layers)), bases, origin, args.city, places).save(args.output / "radar.png")
    sheet("Chmury: bia\u0142a warstwa na dw\u00f3ch t\u0142ach", viewport + "pr\u00f3bka syntetyczna",
          "Ta sama maska przezroczysto\u015bci po obu stronach. Geografia: Natural Earth.",
          [("Symulacja pokrycia chmurami", synthetic_layer())], bases, origin, args.city, places
          ).save(args.output / "chmury.png")
    print(f"{args.output}: radar.png, chmury.png")
    print(f"Radar nontransparent pixels: {WIDTH * HEIGHT - layers[0].getchannel('A').histogram()[0]}")


if __name__ == "__main__":
    main()
