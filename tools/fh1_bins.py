#!/usr/bin/env python3
"""Mean times by draws a frame, from the 10 s reports of fh1nx_*.log: python3 tools/fh1_bins.py LOG [LOG ...]
One table per log, so two builds are compared at equal load (the route differs from drive to drive)."""
import re
import sys

PARTS = ('frame', 'game', 'dec', 'rec', 'gpu', 'scene', 'refl', 'nodepth', 'copies', 'us/draw')


def reports(path):
    cur = None
    for line in open(path, errors='replace'):
        m = re.search(r'command threads, last .*\(frame ([\d.]+) ms\), (\d+) draws a frame; CPU a frame: decoder ([\d.]+) ms '
                      r'\(longest [\d.]+\), recorder ([\d.]+) ms', line)
        if m:
            cur = dict(frame=float(m[1]), draws=int(m[2]), dec=float(m[3]), rec=float(m[4]))
            continue
        if not cur:
            continue
        m = re.search(r'the decoder ([\d.]+) ms with the ring empty', line)
        if m:
            cur['game'] = float(m[1])
        m = re.search(r'GPU ([\d.]+) ms per frame .*recording a draw ([\d.]+) us', line)
        if m:
            cur['gpu'], cur['us/draw'] = float(m[1]), float(m[2])
        m = re.search(r'GPU shadows [\d.]+ ms, scene ([\d.]+), reflection ([\d.]+), .*copies ([\d.]+), .*scene without depth ([\d.]+)',
                      line)
        if m:
            cur['scene'], cur['refl'], cur['copies'], cur['nodepth'] = map(float, m.groups())
            yield cur
            cur = None


def main():
    for path in sys.argv[1:]:
        bins = {}
        for r in reports(path):
            bins.setdefault(r['draws'] // 500 * 500, []).append(r)
        print(path)
        print('draws      n ' + ' '.join('%7s' % p for p in PARTS))
        for b in sorted(bins):
            rows = bins[b]
            print('%4d+ %6d ' % (b, len(rows)) + ' '.join('%7.1f' % (sum(r.get(p, 0) for r in rows) / len(rows)) for p in PARTS))


if __name__ == '__main__':
    main()
