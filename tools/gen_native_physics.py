#!/usr/bin/env python3
"""Generates optimized C++ native function for sub_82D2F348 (CinematicaSuspension)
from generated/default/pinyon_shift_recomp.156.cpp.
"""
import sys

def transform_suspension():
    with open('generated/default/pinyon_shift_recomp.156.cpp') as f:
        lines = f.readlines()[26636:28153]

    out = []
    out.append('// ---- sub_82D2F348: Suspension kinematics and travel forces (CinematicaSuspension)')
    out.append('inline void CinematicaSuspension(PPCContext& ctx, uint8_t* base) {')
    out.append('  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] { __imp__sub_82D2F348(ctx, base); return; }')
    out.append('  ctx.fpscr.disableFlushMode();')
    out.append('  PPCRegister ctr{};')
    out.append('  PPCXERRegister xer{};')
    out.append('  PPCCRRegister cr0 = ctx.cr0;')
    out.append('  PPCCRRegister cr6 = ctx.cr6;')
    out.append('  PPCRegister r1 = ctx.r1;')
    out.append('  PPCRegister r3 = ctx.r3;')
    out.append('  PPCRegister r4 = ctx.r4;')
    out.append('  PPCRegister r5 = ctx.r5;')
    out.append('  PPCRegister r6 = ctx.r6;')
    out.append('  PPCRegister r7 = ctx.r7;')
    out.append('  PPCRegister r8 = ctx.r8;')
    out.append('  PPCRegister r9 = ctx.r9;')
    out.append('  PPCRegister r10 = ctx.r10;')
    out.append('  PPCRegister r11 = ctx.r11;')
    out.append('  PPCRegister r12 = ctx.r12;')
    for i in range(14, 32):
        out.append(f'  PPCRegister r{i} = ctx.r{i};')
    out.append('  PPCRegister f0 = ctx.f0;')
    for i in range(1, 32):
        out.append(f'  PPCRegister f{i} = ctx.f{i};')
    out.append('  PPCRegister temp{};')
    out.append('  uint32_t ea{};')
    out.append('  const uint32_t orig_sp = r1.u32;')

    # Body lines from 26773 to 28106
    body = lines[26773-26637 : 28106-26637]
    for line in body:
        l = line.rstrip()
        if '__imp__sub_82D49550' in l:
            out.append('  r3.s64 = IndiceElemento284(base, r3.u32, r4.u32);')
            continue
        if '__imp__sub_823F3DF0' in l:
            out.append('  f1.f64 = double(float(std::atan2(float(f1.f64), float(f2.f64))));')
            continue
        if 'REX_CALL_INDIRECT_FUNC(ctr.u32);' in l:
            out.append('  LlamarIndirecta(ctx, base, ctr.u32);')
            continue
        out.append(l)

    out.append('  r1.u32 = orig_sp;')
    out.append('  ctx.r1.u32 = orig_sp;')
    out.append('}')
    return '\n'.join(out)

if __name__ == '__main__':
    susp = transform_suspension()
    with open('app/src/fh1_cinematica_inc.h', 'w') as f:
        f.write('// Auto-generated native physics implementation for sub_82D2F348\n#pragma once\n\n')
        f.write(susp + '\n')
    print('Generated app/src/fh1_cinematica_inc.h successfully')
