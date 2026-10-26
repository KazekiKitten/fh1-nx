#!/usr/bin/env python3
"""Compare every resolved texture of the console replay with the PC replay's (step 1.4's stage-by-stage image check).

    tools/fh1_compare_stages.py --console ~/Port/logs/resolved --pc .local/dumps/opening-5700.fh1frame

The console side: the replay NRO's replay/resolved/<ADDRESS>.bin (fh1_compare_front.py's front.bin layout). The PC side:
<dump>.replay.<ADDRESS>.bin, written by Pinyon Shift's frame replay with --fh1_frame_replay_dump (docs/progress.md has
the command): tiled guest bytes. Each texture's endian, red/blue order and orientation differ with its resolve, so every
combination is tried on a sample and the closest kept (printed with the mean absolute difference, 0-255 per channel).
RGB10A2 and RGBA8 only.
"""
import sys, struct, glob, os
import argparse
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent)); import fh1_compare_front as f
ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
ap.add_argument('--console', required=True, help="the replay NRO's resolved/ folder")
ap.add_argument('--pc', required=True, help='<dump>, whose <dump>.replay.<ADDRESS>.bin the PC replay wrote')
args = ap.parse_args()
rows=[]
for cf in sorted(glob.glob(os.path.join(args.console, '1*.bin'))):
    a=os.path.basename(cf)[:8]
    pf=f'{args.pc}.replay.{a}.bin'
    if not os.path.exists(pf): continue
    cd=open(cf,'rb').read(); w,h,fmt=struct.unpack_from('<3I',cd); cb=cd[12:]; pd=open(pf,'rb').read()
    step=max(1,(w*h)//20000)
    best=None
    for endian in '<>':
        for swap in (0,1):
          for flip in (0,1):
            tot=0;n=0
            for i in range(0,w*h,step):
                x,y=i%w,i//w; py=h-1-y if flip else y
                u=struct.unpack_from('<I',cb,i*4)[0]
                c=f.rgb10(u) if fmt==52 else ((u&255,(u>>8)&255,(u>>16)&255) if fmt==28 else (0,0,0))
                v=struct.unpack_from(endian+'I',pd,f.tiled_offset(x,py,w,2))[0]
                p=f.rgb10(v) if fmt==52 else ((v&255,(v>>8)&255,(v>>16)&255) if fmt==28 else (0,0,0))
                if swap: p=(p[2],p[1],p[0])
                tot+=sum(abs(c[k]-p[k]) for k in range(3)); n+=3
            m=tot/n
            if best is None or m<best[0]: best=(m,endian,swap,flip)
    rows.append((a,w,h,fmt,best))
for a,w,h,fmt,b in rows:
    print(f"{a} {w}x{h} fmt{fmt}: mean diff {b[0]:6.1f}  ({'BE' if b[1]=='>' else 'LE'}{' rb' if b[2] else ''}{' FLIPPED' if b[3] else ''})")
