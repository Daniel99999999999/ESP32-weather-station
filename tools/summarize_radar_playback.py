#!/usr/bin/env python3
"""Summarize complete physical render records; no synthetic frames are counted."""

import math
import re
import statistics as stat
import sys
from collections import defaultdict
from pathlib import Path

FIELDS = re.compile(r'(\w+)=(\d+)(?:/(\d+))?')


def fields(line):
    values = {}
    for key, first, second in FIELDS.findall(line):
        values[key] = int(first)
        if second:
            values[key + 'Max'] = int(second)
    return values


def describe(data):
    s = sorted(data)
    return (f'n={len(s)} avg={stat.mean(s):.2f} min={s[0]} max={s[-1]} '
            f'median={stat.median(s):.2f} p95={s[math.ceil(0.95 * len(s)) - 1]}') if s else 'n=0'


def summarize(lines):
    groups, probes = defaultdict(list), defaultdict(list)
    incomplete = resets = 0
    last_set, last_start, starts = None, None, {}
    intervals, cycles = defaultdict(list), defaultdict(list)
    for line in lines:
        if '[PLAY] frame=' in line:
            p = fields(line)
            if not p['frame'] or p['tiles'] != p['tilesMax']:
                incomplete += 1
                last_set, last_start, starts = None, None, {}
                continue
            period, start, frame = p['set'], p['start'], p['frame']
            if last_set != period or start - last_start > 3 * max(period, p['ms']):
                starts = {}
            elif start > last_start:
                intervals[period].append(start - last_start)
            if frame in starts and start > starts[frame]:
                cycles[period].append(start - starts[frame])
            starts[frame] = start
            last_set, last_start = period, start
            groups[period].append(p)
        elif '[HOST] probe' in line:
            p = fields(line)
            probes[p['state']].append(p['rttUs'])
        elif re.search(r'^rst:|Guru Meditation|task_wdt:', line):
            resets += 1
            last_set, last_start, starts = None, None, {}

    for period, group in sorted(groups.items()):
        print(f'{period} ms | frames={len(group)} unique={len({p["frame"] for p in group})}')
        for key in ('ms', 'sdUs', 'pngUs', 'alphaUs', 'tftUs'):
            print(f'  {key:<8} {describe([p[key] for p in group])}')
        fps = 1000 / stat.mean(intervals[period]) if intervals[period] else 0
        print(f'  interval {describe(intervals[period])} fps={fps:.3f}')
        print(f'  cycle    {describe(cycles[period])}')
        print(f'  heap minimum={min(p["heapMin"] for p in group)}; '
              f'smallest largest block={min(p["blocks"] for p in group)}; '
              f'open PNG files after/max={max(p["files"] for p in group)}/{max(p["filesMax"] for p in group)}')
    for state, data in sorted(probes.items()):
        print(f'UART RTT us state={state} {describe(data)}')
    print(f'incomplete={incomplete}; reset/WDT log lines={resets}')


if __name__ == '__main__':
    summarize(Path(sys.argv[1]).read_text(encoding='utf-8', errors='replace').splitlines())
