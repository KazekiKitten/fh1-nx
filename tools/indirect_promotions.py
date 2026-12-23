#!/usr/bin/env python3
"""Merge Switch/PC indirect-call census files (fh1_indirect_*.txt) into app/indirect_promotions.txt.

Input line format (from app/src/fh1_pgo.cpp under FH1_PGO_GENERATE):
    <FUNCTION_HEX8> <SITE_DEC> <TOTAL_DEC> <T0_HEX8>:<C0_DEC> [<T1_HEX8>:<C1_DEC> ...]

Output line format (consumed by tools/indirect_calls.py --promote):
    <FUNC_HEX> <SITE> <T0> [T1] [T2] # total=... share=...%
"""
import argparse
import glob
import os
import re
import sys
import tempfile

FUNC_RE = re.compile(r'^DEFINE_REX_FUNC\(sub_([0-9A-F]{8})\) \{$', re.M)


def collect_defined_functions(gen_dir):
    defined = set()
    for path in sorted(glob.glob(os.path.join(gen_dir, '*_recomp.*.cpp'))):
        text = open(path, encoding='utf-8').read()
        for m in FUNC_RE.finditer(text):
            defined.add(m.group(1).upper())
    return defined


def merge_census_files(paths):
    """Return {(func_hex, site_int): [total_int, {target_hex: count_int}]}."""
    sites = {}
    for path in paths:
        with open(path, encoding='utf-8') as f:
            for raw in f:
                line = raw.split('#', 1)[0].strip()
                if not line:
                    continue
                parts = line.split()
                if len(parts) < 4:
                    continue
                fn = parts[0].upper()
                site = int(parts[1])
                total = int(parts[2])
                entry = sites.setdefault((fn, site), [0, {}])
                entry[0] += total
                tmap = entry[1]
                for tok in parts[3:]:
                    if ':' not in tok:
                        continue
                    t, c = tok.split(':', 1)
                    t = t.upper()
                    tmap[t] = tmap.get(t, 0) + int(c)
    return sites


def select_promotions(sites, defined, min_calls=500, min_target_share=0.10, min_total_share=0.85):
    rows = []
    for (fn, site), (total, tmap) in sites.items():
        if total < min_calls:
            continue
        candidates = [(t, c) for t, c in tmap.items() if t in defined and (c / total) >= min_target_share]
        candidates.sort(key=lambda kv: (-kv[1], kv[0]))
        chosen = candidates[:3]
        if not chosen:
            continue
        share = sum(c for _, c in chosen) / total
        if share < min_total_share:
            continue
        rows.append((total, share, fn, site, [t for t, _ in chosen]))
    rows.sort(key=lambda r: (-r[0], r[2], r[3]))
    return rows


def write_promotions(out_path, rows):
    parent = os.path.dirname(os.path.abspath(out_path))
    if parent:
        os.makedirs(parent, exist_ok=True)
    with open(out_path, 'w', encoding='utf-8', newline='\n') as f:
        for total, share, fn, site, targets in rows:
            f.write('%s %d %s # total=%d share=%.1f%%\n' % (fn, site, ' '.join(targets), total, share * 100.0))


def self_test():
    with tempfile.TemporaryDirectory() as td:
        c1 = os.path.join(td, 'fh1_indirect_1.txt')
        c2 = os.path.join(td, 'fh1_indirect_2.txt')
        out = os.path.join(td, 'indirect_promotions.txt')
        with open(c1, 'w', encoding='utf-8') as f:
            f.write('82BC6120 0 400 82FA0001:360 82FA0002:40\n')
            f.write('82BC6120 1 1000 82FA0003:500 82FA0004:400 82FA0005:100\n')
            f.write('824365B0 0 2000 82DEADB0:1900\n')  # undefined target -> filtered
            f.write('824365B0 1 200 82FA0001:200\n')    # below min_calls -> filtered
        with open(c2, 'w', encoding='utf-8') as f:
            f.write('82BC6120 0 600 82FA0001:550 82FA0002:30\n')
            f.write('82BC6120 2 1000 82FA0001:400 82FA0002:300 82FA0003:200 82FA0004:100\n')
        defined = {'82FA0001', '82FA0002', '82FA0003', '82FA0004', '82FA0005'}
        sites = merge_census_files([c1, c2])
        rows = select_promotions(sites, defined, min_calls=500, min_target_share=0.10, min_total_share=0.85)
        assert len(rows) == 3, rows
        # Site (82BC6120, 0): total=1000, 82FA0001=910 (91%), 82FA0002=70 (7% < 10%) -> only 82FA0001
        by_key = {(r[2], r[3]): r for r in rows}
        assert by_key[('82BC6120', 0)][4] == ['82FA0001'], by_key[('82BC6120', 0)]
        # Site (82BC6120, 1): total=1000, 82FA0003=500, 82FA0004=400, 82FA0005=100 -> all 3 (100%)
        assert by_key[('82BC6120', 1)][4] == ['82FA0003', '82FA0004', '82FA0005'], by_key[('82BC6120', 1)]
        # Site (82BC6120, 2): top 3 = 400+300+200 = 900/1000 (90%)
        assert by_key[('82BC6120', 2)][4] == ['82FA0001', '82FA0002', '82FA0003'], by_key[('82BC6120', 2)]
        write_promotions(out, rows)
        lines = open(out, encoding='utf-8').read().splitlines()
        assert len(lines) == 3
        print('indirect_promotions --self-test: OK (3/3 promoted, undefined/low-count filtered)')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('census', nargs='*', help='one or more fh1_indirect_*.txt files')
    ap.add_argument('--gen', default='generated/default', help='generated folder containing *_recomp.*.cpp')
    ap.add_argument('--out', default='app/indirect_promotions.txt', help='output promotion list')
    ap.add_argument('--min-calls', type=int, default=500)
    ap.add_argument('--min-target-share', type=float, default=0.10)
    ap.add_argument('--min-total-share', type=float, default=0.85)
    ap.add_argument('--self-test', action='store_true')
    a = ap.parse_args()
    if a.self_test:
        self_test()
        return
    if not a.census:
        ap.error('at least one census file is required (or pass --self-test)')
    defined = collect_defined_functions(a.gen)
    sites = merge_census_files(a.census)
    rows = select_promotions(sites, defined, a.min_calls, a.min_target_share, a.min_total_share)
    write_promotions(a.out, rows)
    print('indirect_promotions: %d sites read, %d promoted -> %s' % (len(sites), len(rows), a.out))


if __name__ == '__main__':
    main()
