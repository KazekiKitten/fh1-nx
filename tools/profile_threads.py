#!/usr/bin/env python3
"""FH1-nx: reads a console run's rex/rex_profile.log against the ELF of the build that made it.

  tools/profile_threads.py <rex_profile.log> <unstripped.elf> [--maxfps 26] [--from-window 110] [--top 14]
                           [--thread "GPU Recorder"]...

Per frame-rate band: the CPU of each thread; for the named threads (default: recorder, decoder, the game's main and render
threads): the hottest functions by the sampled program counter. The image offsets in the log are the ELF's addresses only
for the build that made the log, so the script first checks that: of the sampled return addresses, the share whose previous
instruction is a call (bl / blr) is ~100 % for the right ELF and a few % for another build (veinte39's log against veinte40's
ELF gave 13 %). Below 80 % the function names are only a guide.
"""
import argparse, bisect, collections, re, struct, subprocess, sys


def load_symbols(elf, nm):
    out = subprocess.run([nm, '-C', '-n', '-S', elf], capture_output=True, text=True).stdout
    syms = []
    for line in out.splitlines():
        p = line.split(None, 3)
        if len(p) == 4 and p[2] in 'Tt':
            syms.append((int(p[0], 16), int(p[1], 16), p[3]))
    syms.sort()
    return syms


def text_segment(elf):
    f = open(elf, 'rb').read()
    phoff = struct.unpack_from('<Q', f, 0x20)[0]
    entsize, num = struct.unpack_from('<HH', f, 0x36)
    for i in range(num):
        t, flags, off, vaddr, _, filesz, _, _ = struct.unpack_from('<IIQQQQQQ', f, phoff + i * entsize)
        if t == 1 and flags & 1:
            return f, vaddr, off, filesz
    raise SystemExit('no executable segment')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('log'); ap.add_argument('elf')
    ap.add_argument('--maxfps', type=float, default=26); ap.add_argument('--from-window', type=int, default=110)
    ap.add_argument('--top', type=int, default=14); ap.add_argument('--thread', action='append')
    ap.add_argument('--nm', default='/opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm')
    a = ap.parse_args()
    threads = a.thread or ['GPU Recorder', 'GPU Commands', 'Guest 8255AE10', 'Guest 825A6320']
    windows = open(a.log, errors='replace').read().split('\n==== ')[1:]
    syms = load_symbols(a.elf, a.nm)
    starts = [s[0] for s in syms]

    def name(o):
        i = bisect.bisect_right(starts, o) - 1
        if i < 0:
            return '?'
        s = syms[i]
        return s[2][:100] if o < s[0] + max(s[1], 1) else '?(gap) after ' + s[2][:60]

    # alignment check
    f, vaddr, off, filesz = text_segment(a.elf)
    ok = tot = 0
    for blk in windows[a.from_window:]:
        for m in re.finditer(r'lr image\+0x([0-9a-f]+)', blk):
            o = int(m.group(1), 16) - 4
            if vaddr <= o < vaddr + filesz - 4:
                ins = struct.unpack_from('<I', f, off + o - vaddr)[0]
                tot += 1
                ok += (ins & 0xFC000000) == 0x94000000 or (ins & 0xFFFFFC1F) == 0xD63F0000
    print(f'alignment: {ok}/{tot} sampled return addresses follow a call ({100.0 * ok / max(1, tot):.0f} %)')

    bands = collections.defaultdict(lambda: collections.defaultdict(list)); count = collections.Counter()
    hot = {t: collections.Counter() for t in threads}
    for idx, blk in enumerate(windows):
        if idx < a.from_window:
            continue
        fps_m = re.search(r'game ([0-9.]+) fps', blk); fps = float(fps_m.group(1)) if fps_m else 0
        band = '<20' if fps < 20 else '20-25' if fps < 25 else '25+'
        count[band] += 1
        for m in re.finditer(r'-- thread (\d+) "([^"]*)": CPU ([0-9.]+)%(.*?)(?=\n-- thread|\Z)', blk, re.S):
            label = m.group(2).strip()
            bands[band][label].append(float(m.group(3)))
            if fps < a.maxfps:
                for t in threads:
                    if label.startswith(t):
                        for pm in re.finditer(r'\n\s+[0-9.]+%\s+pc image\+0x([0-9a-f]+) x(\d+)', m.group(4)):
                            hot[t][name(int(pm.group(1), 16))] += int(pm.group(2))
    for band in ('<20', '20-25', '25+'):
        n = count[band]
        if not n:
            continue
        print(f'\n== {band} FPS: {n} windows (average CPU % of a core)')
        rows = sorted(((sum(v) / n, k) for k, v in bands[band].items()), reverse=True)[:10]
        for avg, k in rows:
            print(f'   {avg:5.1f}  {k}')
    for t in threads:
        c = hot[t]; total = sum(c.values())
        print(f'\n== {t}: hottest functions in windows under {a.maxfps:g} FPS ({total} samples)')
        for k, v in c.most_common(a.top):
            print(f'   {v:5d} {100.0 * v / max(1, total):5.1f} %  {k}')


if __name__ == '__main__':
    main()
