#!/usr/bin/env python3
"""Summarize linked input-section sizes for ESP32 PlatformIO builds."""

import re
import sys
from collections import Counter
from pathlib import Path

LOADED = {'.flash.text', '.flash.rodata', '.flash.appdesc', '.iram0.text',
          '.iram0.vectors', '.dram0.data', '.rtc.text', '.rtc.data'}
ENTRY = re.compile(r'^\s+(?:\.\S+\s+)?0x[0-9a-f]+\s+(0x[0-9a-f]+)\s+(\S.*)$')
ARCHIVE = re.compile(r'([^/]+\.a)\(([^)]+)\)')


def sizes(path):
    groups, objects = Counter(), Counter()
    section = ''
    with path.open(encoding='utf-8', errors='replace') as source:
        for line in source:
            if line.startswith('Cross Reference Table'):
                break
            if line.startswith('.'):
                section = line.split()[0]
            if section not in LOADED:
                continue
            if match := ENTRY.match(line):
                count, filename = match.groups()
                filename = filename.replace('\\', '/').strip()
                if archive := ARCHIVE.search(filename):
                    group, obj = archive.groups()
                elif filename.endswith('.o'):
                    group = 'project' if '/src/' in filename else 'other'
                    obj = filename.rsplit('/', 1)[-1]
                else:
                    continue
                groups[group] += int(count, 16)
                objects[f'{group}/{obj}'] += int(count, 16)
    return groups, objects


if __name__ == '__main__':
    for argument in sys.argv[1:]:
        path = Path(argument)
        groups, objects = sizes(path)
        print(path)
        print('  Largest groups and map/SD/TLS groups:')
        reported = {key for key, _ in groups.most_common(10)}
        reported.update({'libPNGdec.a', 'libSD.a', 'libfatfs.a', 'libWiFiClientSecure.a',
                         'libmbedtls.a', 'libmbedcrypto.a', 'libmbedx509.a', 'libHTTPClient.a'})
        for key in sorted(reported, key=lambda x: (-groups[x], x)):
            print(f'    {groups[key]:8,}  {key}')
        print('  Largest objects and map-related project objects:')
        reported = {key for key, _ in objects.most_common(10)}
        reported.update(k for k in objects if k.startswith(('project/weather_map', 'project/weather_tile',
                                                           'project/touch_gesture', 'project/hardware_diag')))
        for key in sorted(reported, key=lambda x: (-objects[x], x)):
            print(f'    {objects[key]:8,}  {key}')
