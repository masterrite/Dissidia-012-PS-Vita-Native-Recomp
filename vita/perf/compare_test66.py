#!/usr/bin/env python3
"""Summarize matched scenes from Vita logs. Times are seconds since launch."""
import argparse
from pathlib import Path
import re
from statistics import median

STAMP = re.compile(r'^\[\s*([\d.]+)\]\s+(.*)')
PERF = re.compile(r'\[perf\] fps ([\d.]+).*?frame avg ([\d.]+) max ([\d.]+) ms')
CORES = re.compile(r'\[cores\].*?(?:game code|guest residual) ([\d.]+) ms.*?drawing ([\d.]+) ms')


def window(text):
    try:
        scene, start, end = text.split(':')
        start, end = float(start), float(end)
        if not start < end:
            raise ValueError
        return scene, start, end
    except ValueError:
        raise argparse.ArgumentTypeError('expected scene:start:end, in seconds')


def summarize(path, manual):
    lines = [(float(m[1]), m[2]) for line in path.read_text(errors='replace').splitlines()
             if (m := STAMP.match(line))]
    marks = []
    config = ''
    changes = []
    for t, msg in lines:
        if msg.startswith('[bench-config] '):
            config = msg.removeprefix('[bench-config] ')
        elif msg.startswith('[bench] mark '):
            scene = msg.removeprefix('[bench] mark ')
            marks.append((t, f'{scene} ({config})' if config else scene))
            config = ''
        elif re.match(r'\[settings\] bench\.(angle|geometry|map_low|profile) (on|off)$', msg):
            changes.append(t)
    windows = manual or [(scene, t+5, t+35) for t, scene in marks]
    if not windows:
        raise SystemExit(f'{path}: no scene markers; supply --window scene:start:end')
    print(path.name)
    for scene, start, end in windows:
        if not lines or lines[-1][0] < end or (not manual and any(start-5+0.001 < t < end for t, _ in marks)):
            print(f'  {scene}: incomplete window')
            continue
        if any(start <= t <= end for t in changes):
            print(f'  {scene}: switch changed during measurement')
            continue
        perf, cores = [], []
        for t, msg in lines:
            # Keep reports whose nominal lookback fits within the window.
            if start+1 <= t <= end and (m := PERF.match(msg)):
                perf.append(tuple(map(float, m.groups())))
            if start+5 <= t <= end and (m := CORES.match(msg)):
                cores.append(tuple(map(float, m.groups())))
        if not perf or not cores:
            print(f'  {scene}: insufficient perf/core reports')
            continue
        fps, avg, worst = zip(*perf)
        guest, drawing = zip(*cores)
        print(f'  {scene} {start:.1f}–{end:.1f}s: median FPS {median(fps):.1f}, '
              f'frame avg {median(avg):.1f} ms, worst frame {max(worst):.1f} ms, '
              f'guest residual {median(guest):.1f} ms, drawing estimate {median(drawing):.1f} ms '
              f'({len(perf)} perf, {len(cores)} core reports)')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', nargs='+', type=Path)
    parser.add_argument('--window', action='append', type=window,
                        help='manual interval applied to each input; otherwise use its markers')
    args = parser.parse_args()
    for log in args.log:
        summarize(log, args.window)
