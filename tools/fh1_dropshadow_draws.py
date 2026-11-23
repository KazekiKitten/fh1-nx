# Black lines under the AI cars (2026-11-14): the DropShadow draws of a dump with their index buffers (usage: fh1_dropshadow_draws.py <dump> [PS constant name]); needs .local/shaders/containers.
import sys, struct, collections
sys.path.insert(0,'/home/kaze/Port/FH1-nx/tools')
from pathlib import Path
from fh1_frame_draws import read_containers, as_float, REG_CONST, REG_RB_MODECONTROL
from fh1_frame_stats import Dump
dump=sys.argv[1]; want=sys.argv[2] if len(sys.argv)>2 else 'c_shadowColor'
library=collections.defaultdict(list)
for s in read_containers(Path('/home/kaze/Port/FH1-nx/.local/shaders/containers')):
    if s.stage=='pixel': library[s.code].append(s)
d=Dump(Path(dump)); regs=list(d.registers); ps=None; draw=0
i,n=0,len(d.packets)
def vc(r): return tuple(as_float(x) for x in regs[REG_CONST+r*4:REG_CONST+r*4+4])
while i<n:
    h=d.packets[i]; kind=h>>30
    if kind==0:
        count=((h>>16)&0x3FFF)+1; base,one=h&0x7FFF,(h>>15)&1
        for k in range(count):
            reg=base if one else base+k
            if reg<len(regs): regs[reg]=d.packets[i+1+k]
        i+=1+count; continue
    if kind==1:
        r0,r1=d.packets[i]&0x7FF,(d.packets[i]>>11)&0x7FF; regs[r0],regs[r1]=d.packets[i+1],d.packets[i+2]; i+=3; continue
    if kind==2: i+=1; continue
    count=((h>>16)&0x3FFF)+1; op=(h>>8)&0x7F; body=d.packets[i+1:i+1+count]
    if op in (0x27,0x2B) and len(body)>=2 and (body[0]&3)==1:
        size=(body[1]&0xFFFF)*4
        code=d.read(body[0]&~3,size) if op==0x27 else struct.pack(f">{size//4}I",*body[2:2+size//4])
        ps=library.get(code) if code else None
    elif op==0x2D and len(body)>=1:
        index,typ=body[0]&0x7FF,(body[0]>>16)&0xFF
        start={0:0x4000,1:0x4800,2:0x4900,3:0x4908,4:0x2000}.get(typ)
        if start is not None:
            for k,v in enumerate(body[1:]):
                if start+index+k<len(regs): regs[start+index+k]=v
    elif op in (0x22,0x36) and (regs[REG_RB_MODECONTROL]&7) in (4,5):
        draw+=1
        if ps and any(want in c[0] for c in ps[0].constants):
            init=body[1] if op==0x22 else body[0]
            print(f"\ndraw {draw} op {op:02X} initiator {init:08X} indices {init>>16} prim {init&63} VGT_INDX_OFFSET {regs[0x2102]:08X} VGT_MIN {regs[0x2100]:08X} VGT_MAX {regs[0x2101]:08X} packet#{i}")
            print('  body',[hex(x) for x in body[:6]])
            if op==0x22 and len(body)>=4:
                nidx=init>>16; addr=body[2]; size=body[3]
                fmt32=(init>>11)&1
                raw=d.read(addr&0x1FFFFFFF, nidx*(4 if fmt32 else 2))
                if raw:
                    vals=struct.unpack(('>%dI' if fmt32 else '>%dH')%nidx, raw)
                    print('  indices',list(vals),'max',max(vals))
                else: print('  indices: not in the dump, addr %08X'%addr)
    i+=1+count
