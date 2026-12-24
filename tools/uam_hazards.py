#!/usr/bin/env python3
"""Does a compiled shader wait for every result? Reads the Maxwell control codes of DKSH files over every path: a result of a
fixed latency (6 clocks, a predicate 13) read before its stalls have passed, one of a variable latency read or written over
before its barrier is waited for, a source written over before its read barrier. Of a texture's source tuples only the first
register is checked.

    python3 tools/uam_hazards.py shader.dksh ...
"""
import collections
import functools
import struct
import sys

# opcode table: (mask16, value16, name)  from nv50_ir_emit_gm107.cpp
T=[]
def op(v,n,m=0xfff8): T.append((m,v,n))
def alu(lo,n,m=0xfff8,noimm=False):   # 5cxx reg,4cxx cb,38xx imm
    op(0x5c00|lo,n,m); op(0x4c00|lo,n+'.c',m)
    if not noimm: op(0x3800|lo,n+'.i',m&0xfeff if m&0x100 else m)
for lo,n in ((0x10,'IADD'),(0x18,'ISCADD'),(0x20,'IMNMX'),(0x28,'SHR'),(0x40,'LOP'),(0x48,'SHL'),(0x58,'FADD'),(0x60,'FMNMX'),(0x68,'FMUL'),(0x70,'DADD'),(0x80,'DMUL'),(0x88,'?88'),(0x90,'RRO'),(0x98,'MOV'),(0xa0,'SEL'),(0xa8,'F2F'),(0xb0,'F2I'),(0xb8,'I2F'),(0xe0,'I2I'),(0x08,'POPC')): alu(lo,n)
op(0x3100,'?31'); op(0x3300,'?33')
for m,v,n in ((0xff80,0x5980,'FFMA'),(0xff80,0x4980,'FFMA.c'),(0xff80,0x5180,'FFMA.rc'),(0xfe80,0x3280,'FFMA.i'),
 (0xff00,0x5800,'FSET'),(0xff00,0x4800,'FSET.c'),(0xfe00,0x3000,'FSET.i'),
 (0xfff0,0x5bb0,'FSETP'),(0xfff0,0x4bb0,'FSETP.c'),(0xfef0,0x36b0,'FSETP.i'),
 (0xffe0,0x5b60,'ISETP'),(0xffe0,0x4b60,'ISETP.c'),(0xfee0,0x3660,'ISETP.i'),
 (0xfff0,0x5b50,'ISET'),(0xfff0,0x4b50,'ISET.c'),(0xfef0,0x3650,'ISET.i'),
 (0xfff0,0x5ba0,'FCMP'),(0xfff0,0x4ba0,'FCMP.c'),(0xfff0,0x53a0,'FCMP.rc'),(0xfef0,0x36a0,'FCMP.i'),
 (0xfff0,0x5b40,'ICMP'),(0xfff0,0x4b40,'ICMP.c'),(0xfff0,0x5340,'ICMP.rc'),(0xfef0,0x3640,'ICMP.i'),
 (0xfff8,0x5bc0,'PRMT'),(0xfff8,0x4bc0,'PRMT.c'),(0xfff8,0x53c0,'PRMT.rc'),(0xfef8,0x36c0,'PRMT.i'),
 (0xffc0,0x5b00,'XMAD'),(0xff00,0x4e00,'XMAD.c'),(0xff00,0x5100,'XMAD.rc'),(0xfec0,0x3600,'XMAD.i'),
 (0xfffc,0x5cc0,'IADD3'),(0xfff8,0x5cc0,'IADD3'),(0xfff0,0x4cc0,'IADD3.c'),(0xfef0,0x38c0,'IADD3.i'),
 (0xfff8,0x5bf0,'BFI'),(0xfef8,0x36f0,'BFI.i'),(0xfff8,0x5be0,'LOP3'),(0xfe00,0x3c00,'LOP3.i'),(0xfe00,0x0200,'LOP3.c'),
 (0xfff8,0x5c00,'BFE'),(0xfef8,0x3800,'BFE.i'),(0xfff8,0x4c00,'BFE.c'),
 (0xfff8,0x5cf8,'SHF'),(0xfef8,0x38f8,'SHF.i'),
 (0xf000,0x0000,'MOV32I'),(0xfc00,0x0400,'LOP32I'),(0xfe00,0x1c00,'IADD32I'),(0xff00,0x0800,'FADD32I'),(0xff00,0x1e00,'FMUL32I'),(0xfc00,0x0c00,'FFMA32I'),
 (0xfff8,0x5080,'MUFU'),(0xffff,0x50b0,'NOP'),(0xffc0,0xef40,'LDL'),(0xffc0,0xef80,'LDC'),(0xfff8,0xefd8,'ALD'),(0xfff8,0xeff0,'AST'),(0xfff8,0xeed0,'LDG'),(0xfff8,0xef90,'LDC'),
 (0xff00,0xe000,'IPA'),(0xfff0,0xe240,'BRA'),(0xfff0,0xe290,'SSY'),(0xfff0,0xe2a0,'PBK'),(0xfff0,0xe2b0,'PCNT'),(0xfff0,0xe300,'EXIT'),(0xfff0,0xe330,'KIL'),(0xfff0,0xe340,'BRK'),(0xfff8,0xf0f8,'SYNC'),(0xfff8,0xf0c8,'S2R'),
 (0xff00,0xd000,'TLDS16'),(0xff00,0xd200,'TLDS'),(0xf800,0xd800,'TEXS'),(0xff00,0xda00,'TLDS'),(0xff00,0xdf00,'TLD4S'),(0xfff8,0xdf48,'TXQ'),(0xf800,0xc000,'TEX'),(0xff00,0xdc00,'TLD'),(0xfff8,0x5d10,'HADD2'),(0xfff8,0x5d08,'HMUL2'),(0xfff8,0x5d00,'HFMA2'),(0xfff8,0x5d18,'HSET2'),(0xfff8,0x5090,'PSETP')): T.append((m,v,n))
@functools.lru_cache(None)
def name(h):
    best=None
    for m,v,n in T:
        if h&m==v and (best is None or bin(m).count('1')>best[0]): best=(bin(m).count('1'),n)
    return best[1] if best else '?%04x'%h

def prog(x):
    ctl=struct.unpack_from('<I',x,8)[0]; po=struct.unpack_from('<I',x,16)[0]
    ph=struct.unpack_from('<6I',x,po); return ph, x[ctl+ph[1]+0x50:]  # sph 0x50
def insns(x):
    ph,c=prog(x); out=[]
    for o in range(0,len(c)-31,32):
        s,a,b_,d=struct.unpack_from('<4Q',c,o)
        for i,w in enumerate((a,b_,d)):
            if (w>>48)&0xfff0==0xe240 and (w>>20)&0xffffff in (0xfffff8,0xfffff0): return ph,out
            out.append((w,(s>>(21*i))&0x1fffff))
    raise ValueError('no end')

VAR={'IPA','MUFU','F2F','F2I','I2F','I2I','POPC','LDC','LDG','LDL','ALD','TEX','TEXS','TLD','TLDS','TLDS16','TLD4S','TXQ','S2R'}   # results by barrier
def regs(w):
    """(gpr written, gpr read, pred written, pred read); wide operands of texture sources: first register only"""
    n=name(w>>48); b=n.split('.')[0]; h=w>>48; d=w&255; a=(w>>8)&255; B=(w>>20)&255; C=(w>>39)&255
    wr=[];rd=[];pw=[];pr=[]
    g=(w>>16)&7
    if g!=7: pr.append(g)
    if b in('NOP','EXIT','BRA','SSY','PBK','PCNT','BRK','SYNC','KIL','CONT'): return wr,rd,pw,pr,b
    if b in('FSETP','ISETP','PSETP'):
        pw+=[p for p in((w>>3)&7,w&7) if p!=7]; pr+=[p for p in((w>>39)&7,) if p!=7]
        if b=='PSETP': return wr,rd,pw,pr+[p for p in((w>>12)&7,(w>>29)&7) if p!=7],b
        rd.append(a)
        if h>>12==5: rd.append(B)
        return wr,rd,pw,pr,b
    if b=='AST':
        k=((w>>47)&3)+1; rd+=range(d,d+k) if d!=255 else []; return wr,rd+[a],pw,pr,b
    if b=='LDG':
        s=(w>>48)&7; k={4:1,5:2,6:4}.get(s,1); wr+=range(d,d+k); return wr,rd+[a]+([a+1] if a!=255 and (w>>45)&1 else []),pw,pr,b
    if b=='ALD': wr+=range(d,d+((w>>47)&3)+1); return wr,[a],pw,pr,b
    if b=='LDC': wr+=range(d,d+(2 if (w>>48)&7==5 else 1)); return wr,[a],pw,pr,b
    if b in('TEXS','TLDS','TLDS16','TLD4S'):
        d2=(w>>28)&255; two=d2!=255; m=(w>>50)&7
        cnt={'TLD4S':4}.get(b) or ([1,1,1,1,2,2,2,2][m] if not two else [3,3,3,3,4,4,4,4][m] if m<4 else 4)
        half=not (w>>59)&1
        if half or b=='TLD4S': wr+=[d]+([d2] if two else [])
        else:
            wr+=[d]+([d+1] if (two or m>=4) and d!=255 else [])+([d2]+([d2+1] if m==4 else []) if two else [])
        return wr,[a,B],pw,pr,b
    if b in('TEX','TLD','TXQ'):
        wr+=range(d,d+bin((w>>31)&15).count('1')) if d!=255 else []; return wr,[a]+([B] if b!='TXQ' else []),pw,pr,b
    if b=='IPA': return [d],[a,B,C],pw,pr,b
    if b=='S2R': return [d],[],pw,pr,b
    if b=='MUFU': return [d],[a],pw,pr,b
    wr.append(d)
    reg=(h>>12)==5; 
    if b=='MOV32I': return wr,rd,pw,pr,b
    if b.endswith('32I'): return wr,[a]+([d] if b=='FFMA32I' else []),pw,pr,b
    if b in('F2F','F2I','I2F','I2I','POPC','RRO','MOV'): return wr,[B] if h>>8 in(0x5c,) else [],pw,pr,b
    rd.append(a)
    three=b in('FFMA','XMAD','PRMT','ICMP','FCMP','BFI','LOP3','IADD3','HFMA2')
    rc=n.endswith('.rc')
    if rc: rd.append(C)
    else:
        if h>>8 in(0x59,0x58,0x5b,0x5c,0x5d): rd.append(B)
        if three: rd.append(C)
    if b in('FSET','ISET','SEL','FMNMX','IMNMX'):
        p=(w>>39)&7
        if p!=7: pr.append(p)
    return wr,rd,pw,pr,b
def check(x):
    ph,ins=insns(x); D=[regs(w) for w,_ in ins]; N=len(ins); bad=[]
    # byte address of slot i -> successor map
    adr=[32*(i//3)+8*(i%3+1) for i in range(N)]; at={a:i for i,a in enumerate(adr)}
    def tgt(i,w):
        o=(w>>20)&0xffffff; o-= (o&0x800000)<<1; t=adr[i]+8+o
        return at.get(t if t%32 else t+8)
    # joins (SYNC / BRK / CONT) go to any target of a SSY / PBK / PCNT
    J=[tgt(i,ins[i][0]) for i in range(N) if D[i][4] in('SSY','PBK','PCNT')]
    succ=[]
    for i,(w,_) in enumerate(ins):
        b=D[i][4]; cond=(w>>16)&15!=7; s=[]
        if b=='BRA': s=[tgt(i,w)]+([i+1] if cond else [])
        elif b in('SYNC','BRK','CONT'): s=J+([i+1] if cond else [])
        elif b=='EXIT' and not cond: s=[]
        else: s=[i+1]
        succ.append([t for t in s if t is not None and t<N])
    # state: reg -> cycles left (fixed), barrier -> (regs being written, regs being read)
    G=[(w>>16)&15 for w,_ in ins]
    def other(q,i): return q is not None and q!=7 and G[i]==q^8  # the other arm of a flattened if
    gd={}
    S=[None]*N; S[0]=({},{},{}); work=[0]
    while work:
        i=work.pop(); fx,bw,br=S[i]; w,s=ins[i]; wr,rd,pw,pr,b=D[i]
        fx=dict(fx);bw=dict(bw);br=dict(br)
        if b=='TXQ' and rd[0]==255: bad.append((i,'txq level rz','r',255))  # wrong sizes on the console (2026-12-24)
        stall=s&15; wb=(s>>5)&7; rb=(s>>8)&7; wait=(s>>11)&63
        for k in range(6):
            if wait>>k&1: bw.pop(k,None); br.pop(k,None)
        W=[('r',r) for r in wr if r!=255]+[('p',p) for p in pw]; R=[('r',r) for r in rd if r!=255]+[('p',p) for p in pr]
        for r in R:
            if fx.get(r,0)>0 and not other(gd.get(r),i): bad.append((i,'fixed',r,fx[r]))
            for k,v in bw.items():
                if r in v: bad.append((i,'raw bar',r,k))
        for r in W:
            for k,v in bw.items():
                if r in v: bad.append((i,'waw bar',r,k))
            for k,v in br.items():
                if r in v: bad.append((i,'war bar',r,k))
        if b in VAR:
            if W:
                if wb==7: bad.append((i,'no write barrier',W[0],b))
                else: bw[wb]=bw.get(wb,frozenset())|frozenset(W)
            left=set(R)-set(W)
            if rb!=7: br[rb]=br.get(rb,frozenset())|frozenset(left)
            for r in W: fx.pop(r,None)
        else:
            for r in W: fx[r]=13 if r[0]=='p' else 6; gd[r]=G[i]
        if (wb!=7 or rb!=7) and stall<2 and i+1<N and any((ins[i+1][1]>>11)&63&(1<<q) for q in(wb,rb) if q!=7): bad.append((i,'barrier not active',b,stall))
        st=stall or 1
        fx={r:c-st for r,c in fx.items() if c>st}
        for t in succ[i]:
            o=S[t]
            if o is None: S[t]=(fx,bw,br); work.append(t); continue
            nf=dict(o[0]);nw=dict(o[1]);nr=dict(o[2])
            for r,c in fx.items(): nf[r]=max(nf.get(r,0),c)
            for a_,c_ in((nw,bw),(nr,br)):
                for k,v in c_.items(): a_[k]=a_.get(k,frozenset())|v
            if (nf,nw,nr)!=o: S[t]=(nf,nw,nr); work.append(t)
    return bad,sum(s is None for s in S),N

if __name__ == '__main__':
    bad = 0
    for path in sys.argv[1:]:
        for slot, kind, what, more in sorted(set(check(open(path, 'rb').read())[0])):
            print(path, 'instruction', slot, kind, what, more)
            bad += 1
    print(len(sys.argv) - 1, 'shaders,', bad, 'hazards')
    sys.exit(bad != 0)
