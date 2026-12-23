#!/usr/bin/env python3
"""renut-ultimate port 73 (2026-11-11): sasrt-nx's tool as it was that day (the base runs it with
--gen app/generated). sasrt-nx (2026-11-11, machine-copy idea 43, B3): vupkd3d128 type 0 (D3DCOLOR to four floats 1.0 + byte/2^23) as one
NEON table lookup (post-codegen step, before tools/localize_native.py so the copies get it too).

The generator writes it lane by lane (sdk/src/codegen/builders/vector.cpp, "TODO: Vectorize"):
    vTemp.u32[0] = ctx.v62.u8[3] | 0x3F800000;   ... [1] = .u8[0], [2] = .u8[1], [3] = .u8[2]
    ctx.v8 = vTemp;
which GCC builds in two general registers (bfxil / bfi) and moves to the vector unit: seven instructions and two
GPR-to-SIMD transfers, in WaterThread's inner loop (sub_8286C230) on every iteration. The four lane lines become
REX_VUPKD3D_COLOR(vTemp, src): on AArch64 `tbx` over a vector of 1.0f (bytes 00 00 80 3F per lane) with the indices
{3,-,-,-, 0,-,-,-, 1,-,-,-, 2,-,-,-}: each lane's low byte is the source byte, the other three keep 00 80 3F, which is
`byte | 0x3F800000` exactly. Elsewhere, or with REX_VUPKD3D_LANES, the macro is the four lane lines. The line
`dst = vTemp;` stays.

  python tools/vupkd3d_neon.py --gen app/generated/default [--check] [--restore]
Idempotent: the rewritten lines no longer match; --restore writes the four lane lines back.
"""
import argparse
import glob
import os
import re
import sys

LANES = re.compile(r'^(\t+)vTemp\.u32\[0\] = ([\w.]+)\.u8\[3\] \| 0x3F800000;\n'
                   r'\1vTemp\.u32\[1\] = \2\.u8\[0\] \| 0x3F800000;\n'
                   r'\1vTemp\.u32\[2\] = \2\.u8\[1\] \| 0x3F800000;\n'
                   r'\1vTemp\.u32\[3\] = \2\.u8\[2\] \| 0x3F800000;\n', re.M)
MACRO_USE = re.compile(r'^(\t+)REX_VUPKD3D_COLOR\(vTemp, ([\w.]+)\);\n', re.M)
# renut-ultimate (2026-11-16, port 144; tw2de_nx's vec_neon_forms.py REX_VUPKD3D_SHORT2, exact): type 1 (NORMSHORT2:
# 3.0 + each of two shorts as bits, then 0.0 and 1.0) as SXTL and one add, where it took two halfword loads, two
# integer adds and four lane stores. temp (the generator's scratch) keeps the value the old form's last statements left.
# Only the generator's default form (vupkd3d_exact's NaN form stays as it is).
SHORT2 = re.compile(r'^(\t+)temp\.f32 = 3\.0f;\n'
                    r'\1temp\.s32 \+= ([\w.]+)\.s16\[1\];\n'
                    r'\1vTemp\.f32\[3\] = temp\.f32;\n'
                    r'\1temp\.f32 = 3\.0f;\n'
                    r'\1temp\.s32 \+= \2\.s16\[0\];\n'
                    r'\1vTemp\.f32\[2\] = temp\.f32;\n'
                    r'\1vTemp\.f32\[1\] = 0\.0f;\n'
                    r'\1vTemp\.f32\[0\] = 1\.0f;\n', re.M)
SHORT2_USE = re.compile(r'^(\t+)REX_VUPKD3D_SHORT2\(vTemp, temp, ([\w.]+)\);\n', re.M)
SHORT2_LINES = ('{0}temp.f32 = 3.0f;\n{0}temp.s32 += {1}.s16[1];\n{0}vTemp.f32[3] = temp.f32;\n{0}temp.f32 = 3.0f;\n'
                '{0}temp.s32 += {1}.s16[0];\n{0}vTemp.f32[2] = temp.f32;\n{0}vTemp.f32[1] = 0.0f;\n{0}vTemp.f32[0] = 1.0f;\n')
# Wave 6-C1: vupkd3d128 dst,src,20 (FLOAT16_4 -> FP32) and vpkd3d128 dst,src,5,2,{0,2} (FP32 -> FLOAT16_4).
F16_UNPACK = re.compile(
    r'^(\t+)temp\.u32 = ([\w.]+)\.u16\[3\];\n'
    r'\1vTemp\.u32\[0\] = \(\(temp\.u32 & 0x8000\) << 16\) \| \(\(\(temp\.u32 & 0x7C00\) \+ 0x1C000\) << 13\) \| \(\(temp\.u32 & 0x03FF\) << 13\);\n'
    r'\1if \(\(temp\.u32 & 0x7C00\) == 0\) vTemp\.u32\[0\] = \(temp\.u32 & 0x8000\) << 16;\n'
    r'\1([\w.]+)\.u32\[3\] = vTemp\.u32\[0\];\n'
    r'\1temp\.u32 = \2\.u16\[2\];\n'
    r'\1vTemp\.u32\[0\] = \(\(temp\.u32 & 0x8000\) << 16\) \| \(\(\(temp\.u32 & 0x7C00\) \+ 0x1C000\) << 13\) \| \(\(temp\.u32 & 0x03FF\) << 13\);\n'
    r'\1if \(\(temp\.u32 & 0x7C00\) == 0\) vTemp\.u32\[0\] = \(temp\.u32 & 0x8000\) << 16;\n'
    r'\1\3\.u32\[2\] = vTemp\.u32\[0\];\n'
    r'\1temp\.u32 = \2\.u16\[1\];\n'
    r'\1vTemp\.u32\[0\] = \(\(temp\.u32 & 0x8000\) << 16\) \| \(\(\(temp\.u32 & 0x7C00\) \+ 0x1C000\) << 13\) \| \(\(temp\.u32 & 0x03FF\) << 13\);\n'
    r'\1if \(\(temp\.u32 & 0x7C00\) == 0\) vTemp\.u32\[0\] = \(temp\.u32 & 0x8000\) << 16;\n'
    r'\1\3\.u32\[1\] = vTemp\.u32\[0\];\n'
    r'\1temp\.u32 = \2\.u16\[0\];\n'
    r'\1vTemp\.u32\[0\] = \(\(temp\.u32 & 0x8000\) << 16\) \| \(\(\(temp\.u32 & 0x7C00\) \+ 0x1C000\) << 13\) \| \(\(temp\.u32 & 0x03FF\) << 13\);\n'
    r'\1if \(\(temp\.u32 & 0x7C00\) == 0\) vTemp\.u32\[0\] = \(temp\.u32 & 0x8000\) << 16;\n'
    r'\1\3\.u32\[0\] = vTemp\.u32\[0\];\n', re.M)
F16_UNPACK_USE = re.compile(r'^(\t+)REX_VUPKD3D_FLOAT16_4\(([\w.]+), ([\w.]+), temp, vTemp\);\n', re.M)
F16_UNPACK_LINES = ''.join(
    '{0}temp.u32 = {2}.u16[%d];\n'
    '{0}vTemp.u32[0] = ((temp.u32 & 0x8000) << 16) | (((temp.u32 & 0x7C00) + 0x1C000) << 13) | ((temp.u32 & 0x03FF) << 13);\n'
    '{0}if ((temp.u32 & 0x7C00) == 0) vTemp.u32[0] = (temp.u32 & 0x8000) << 16;\n'
    '{0}{1}.u32[%d] = vTemp.u32[0];\n' % (k, k) for k in (3, 2, 1, 0))

def _f16_pack_re(off):
    d = [str(k + off) for k in (3, 2, 1, 0)]
    return re.compile(
        r'^(\t+)temp\.u32 = \(([\w.]+)\.u32\[3\]&0x7FFFFFFF\);\n'
        r'\1vTemp\.u8\[0\] = \(temp\.f32 != temp\.f32\) \|\| \(temp\.f32 > 65504\.0f\) \? 0xFF : \(\(\2\.u32\[3\]&0x7f800000\)>>23\);\n'
        r'\1temp\.u16 = vTemp\.u8\[0\] != 0xFF \? \(\(\2\.u32\[3\]&0x7FE000\)>>13\) : 0x0;\n'
        r'\1([\w.]+)\.u16\[' + d[0] + r'\] = vTemp\.u8\[0\] != 0xFF \? \(vTemp\.u8\[0\] > 0x70 \? \(\(\(vTemp\.u8\[0\]-0x70\)<<10\)\+temp\.u16\) : \(0x71-vTemp\.u8\[0\] > 31 \? 0x0 : \(\(0x400\+temp\.u16\)>>\(0x71-vTemp\.u8\[0\]\)\)\)\) : 0x7FFF;\n'
        r'\1\3\.u16\[' + d[0] + r'\] \|= \(\(\2\.u32\[3\]&0x80000000\)>>16\);\n'
        r'\1temp\.u32 = \(\2\.u32\[2\]&0x7FFFFFFF\);\n'
        r'\1vTemp\.u8\[0\] = \(temp\.f32 != temp\.f32\) \|\| \(temp\.f32 > 65504\.0f\) \? 0xFF : \(\(\2\.u32\[2\]&0x7f800000\)>>23\);\n'
        r'\1temp\.u16 = vTemp\.u8\[0\] != 0xFF \? \(\(\2\.u32\[2\]&0x7FE000\)>>13\) : 0x0;\n'
        r'\1\3\.u16\[' + d[1] + r'\] = vTemp\.u8\[0\] != 0xFF \? \(vTemp\.u8\[0\] > 0x70 \? \(\(\(vTemp\.u8\[0\]-0x70\)<<10\)\+temp\.u16\) : \(0x71-vTemp\.u8\[0\] > 31 \? 0x0 : \(\(0x400\+temp\.u16\)>>\(0x71-vTemp\.u8\[0\]\)\)\)\) : 0x7FFF;\n'
        r'\1\3\.u16\[' + d[1] + r'\] \|= \(\(\2\.u32\[2\]&0x80000000\)>>16\);\n'
        r'\1temp\.u32 = \(\2\.u32\[1\]&0x7FFFFFFF\);\n'
        r'\1vTemp\.u8\[0\] = \(temp\.f32 != temp\.f32\) \|\| \(temp\.f32 > 65504\.0f\) \? 0xFF : \(\(\2\.u32\[1\]&0x7f800000\)>>23\);\n'
        r'\1temp\.u16 = vTemp\.u8\[0\] != 0xFF \? \(\(\2\.u32\[1\]&0x7FE000\)>>13\) : 0x0;\n'
        r'\1\3\.u16\[' + d[2] + r'\] = vTemp\.u8\[0\] != 0xFF \? \(vTemp\.u8\[0\] > 0x70 \? \(\(\(vTemp\.u8\[0\]-0x70\)<<10\)\+temp\.u16\) : \(0x71-vTemp\.u8\[0\] > 31 \? 0x0 : \(\(0x400\+temp\.u16\)>>\(0x71-vTemp\.u8\[0\]\)\)\)\) : 0x7FFF;\n'
        r'\1\3\.u16\[' + d[2] + r'\] \|= \(\(\2\.u32\[1\]&0x80000000\)>>16\);\n'
        r'\1temp\.u32 = \(\2\.u32\[0\]&0x7FFFFFFF\);\n'
        r'\1vTemp\.u8\[0\] = \(temp\.f32 != temp\.f32\) \|\| \(temp\.f32 > 65504\.0f\) \? 0xFF : \(\(\2\.u32\[0\]&0x7f800000\)>>23\);\n'
        r'\1temp\.u16 = vTemp\.u8\[0\] != 0xFF \? \(\(\2\.u32\[0\]&0x7FE000\)>>13\) : 0x0;\n'
        r'\1\3\.u16\[' + d[3] + r'\] = vTemp\.u8\[0\] != 0xFF \? \(vTemp\.u8\[0\] > 0x70 \? \(\(\(vTemp\.u8\[0\]-0x70\)<<10\)\+temp\.u16\) : \(0x71-vTemp\.u8\[0\] > 31 \? 0x0 : \(\(0x400\+temp\.u16\)>>\(0x71-vTemp\.u8\[0\]\)\)\)\) : 0x7FFF;\n'
        r'\1\3\.u16\[' + d[3] + r'\] \|= \(\(\2\.u32\[0\]&0x80000000\)>>16\);\n', re.M)

F16_PACK_0 = _f16_pack_re(0)
F16_PACK_4 = _f16_pack_re(4)
F16_PACK_USE = re.compile(r'^(\t+)REX_VPKD3D_FLOAT16_4\(([\w.]+), ([\w.]+), temp, vTemp, ([04])\);\n', re.M)
def _f16_pack_lines(indent, dst, src, off):
    return ''.join(
        f'{indent}temp.u32 = ({src}.u32[{k}]&0x7FFFFFFF);\n'
        f'{indent}vTemp.u8[0] = (temp.f32 != temp.f32) || (temp.f32 > 65504.0f) ? 0xFF : (({src}.u32[{k}]&0x7f800000)>>23);\n'
        f'{indent}temp.u16 = vTemp.u8[0] != 0xFF ? (({src}.u32[{k}]&0x7FE000)>>13) : 0x0;\n'
        f'{indent}{dst}.u16[{k + off}] = vTemp.u8[0] != 0xFF ? (vTemp.u8[0] > 0x70 ? (((vTemp.u8[0]-0x70)<<10)+temp.u16) : (0x71-vTemp.u8[0] > 31 ? 0x0 : ((0x400+temp.u16)>>(0x71-vTemp.u8[0])))) : 0x7FFF;\n'
        f'{indent}{dst}.u16[{k + off}] |= (({src}.u32[{k}]&0x80000000)>>16);\n'
        for k in (3, 2, 1, 0))

MARKER ='// rexglue ports: vupkd3d128 type 0 as one table lookup (tools/vupkd3d_neon.py)'
END = '// (end of tools/vupkd3d_neon.py)\n'
MACROS = MARKER + '''
#ifndef REX_VUPKD3D_COLOR
#if (defined(__aarch64__) || defined(_M_ARM64)) && !defined(REX_VUPKD3D_LANES)
#include <arm_neon.h>
#define REX_VUPKD3D_COLOR(dst, src)                                                                             \\
  do {                                                                                                          \\
    const uint8x16_t rex_vupkd3d_idx_ = {3, 0xFF, 0xFF, 0xFF, 0, 0xFF, 0xFF, 0xFF,                             \\
                                         1, 0xFF, 0xFF, 0xFF, 2, 0xFF, 0xFF, 0xFF};                            \\
    vst1q_u8((dst).u8, vqtbx1q_u8(vreinterpretq_u8_f32(vdupq_n_f32(1.0f)), vld1q_u8((src).u8), rex_vupkd3d_idx_)); \\
  } while (0)
#else
#define REX_VUPKD3D_COLOR(dst, src)                \\
  do {                                             \\
    (dst).u32[0] = (src).u8[3] | 0x3F800000;       \\
    (dst).u32[1] = (src).u8[0] | 0x3F800000;       \\
    (dst).u32[2] = (src).u8[1] | 0x3F800000;       \\
    (dst).u32[3] = (src).u8[2] | 0x3F800000;       \\
  } while (0)
#endif
#endif
// renut-ultimate (port 144; tw2de_nx's): type 1, NORMSHORT2 (SXTL, one add, the constant half {1.0f, 0}).
#ifndef REX_VUPKD3D_SHORT2
#if (defined(__aarch64__) || defined(_M_ARM64)) && !defined(REX_VUPKD3D_LANES)
#define REX_VUPKD3D_SHORT2(dst, tmp, src)                                                                         \\
  do {                                                                                                            \\
    const int32x2_t rex_vupkd3d_s2_ =                                                                             \\
        vadd_s32(vget_low_s32(vmovl_s16(vld1_s16((src).s16))), vdup_n_s32(0x40400000));                          \\
    const int32x2_t rex_vupkd3d_lo_ = {0x3F800000, 0};                                                            \\
    vst1q_s32((dst).s32, vcombine_s32(rex_vupkd3d_lo_, rex_vupkd3d_s2_));                                         \\
    (tmp).s32 = vget_lane_s32(rex_vupkd3d_s2_, 0);                                                                \\
  } while (0)
#else
#define REX_VUPKD3D_SHORT2(dst, tmp, src)          \\
  do {                                             \\
    (tmp).f32 = 3.0f;                              \\
    (tmp).s32 += (src).s16[1];                     \\
    (dst).f32[3] = (tmp).f32;                      \\
    (tmp).f32 = 3.0f;                              \\
    (tmp).s32 += (src).s16[0];                     \\
    (dst).f32[2] = (tmp).f32;                      \\
    (dst).f32[1] = 0.0f;                           \\
    (dst).f32[0] = 1.0f;                           \\
  } while (0)
#endif
#endif
// Wave 6-C1: vupkd3d128 type 20 (FLOAT16_4 -> FP32) and vpkd3d128 5,2,{0,2} (FP32 -> FLOAT16_4) as branchless NEON.
#ifndef REX_VUPKD3D_FLOAT16_4
#if (defined(__aarch64__) || defined(_M_ARM64)) && !defined(REX_VUPKD3D_LANES)
#define REX_VUPKD3D_FLOAT16_4(dst, src, tmp, vtmp)                                                                 \\
  do {                                                                                                             \\
    const uint32x4_t rex_h_ = vmovl_u16(vld1_u16((src).u16));                                                      \\
    const uint32x4_t rex_sign_ = vshlq_n_u32(vandq_u32(rex_h_, vdupq_n_u32(0x8000u)), 16);                         \\
    const uint32x4_t rex_exp_ = vandq_u32(rex_h_, vdupq_n_u32(0x7C00u));                                           \\
    const uint32x4_t rex_norm_ = vorrq_u32(                                                                        \\
        rex_sign_, vshlq_n_u32(vaddq_u32(vandq_u32(rex_h_, vdupq_n_u32(0x7FFFu)), vdupq_n_u32(0x1C000u)), 13));    \\
    const uint32x4_t rex_res_ = vbslq_u32(vceqq_u32(rex_exp_, vdupq_n_u32(0u)), rex_sign_, rex_norm_);             \\
    vst1q_u32((dst).u32, rex_res_);                                                                                \\
    (tmp).u32 = vgetq_lane_u32(rex_h_, 0);                                                                         \\
    (vtmp).u32[0] = vgetq_lane_u32(rex_res_, 0);                                                                   \\
  } while (0)
#else
#define REX_VUPKD3D_FLOAT16_4(dst, src, tmp, vtmp)                                                                 \\
  do {                                                                                                             \\
    for (int rex_i_ = 3; rex_i_ >= 0; --rex_i_) {                                                                  \\
      (tmp).u32 = (src).u16[rex_i_];                                                                               \\
      (vtmp).u32[0] = (((tmp).u32 & 0x8000u) << 16) | ((((tmp).u32 & 0x7C00u) + 0x1C000u) << 13) |                 \\
                      (((tmp).u32 & 0x03FFu) << 13);                                                               \\
      if (((tmp).u32 & 0x7C00u) == 0u) (vtmp).u32[0] = ((tmp).u32 & 0x8000u) << 16;                                \\
      (dst).u32[rex_i_] = (vtmp).u32[0];                                                                           \\
    }                                                                                                              \\
  } while (0)
#endif
#endif
#ifndef REX_VPKD3D_FLOAT16_4
#if (defined(__aarch64__) || defined(_M_ARM64)) && !defined(REX_VUPKD3D_LANES)
#define REX_VPKD3D_FLOAT16_4(dst, src, tmp, vtmp, half_off)                                                        \\
  do {                                                                                                             \\
    const uint32x4_t rex_u_ = vld1q_u32((src).u32);                                                                \\
    const uint32x4_t rex_absu_ = vandq_u32(rex_u_, vdupq_n_u32(0x7FFFFFFFu));                                      \\
    const uint32x4_t rex_sat_ = vcgtq_u32(rex_absu_, vdupq_n_u32(0x477FE000u));                                    \\
    const uint32x4_t rex_exp_ = vshrq_n_u32(vandq_u32(rex_u_, vdupq_n_u32(0x7F800000u)), 23);                      \\
    const uint32x4_t rex_mant_ = vshrq_n_u32(vandq_u32(rex_u_, vdupq_n_u32(0x007FE000u)), 13);                     \\
    const uint32x4_t rex_norm_ = vaddq_u32(vshlq_n_u32(vsubq_u32(rex_exp_, vdupq_n_u32(0x70u)), 10), rex_mant_);   \\
    const uint32x4_t rex_sh_ = vsubq_u32(vdupq_n_u32(0x71u), rex_exp_);                                            \\
    const uint32x4_t rex_sub_ = vandq_u32(                                                                         \\
        vshlq_u32(vaddq_u32(vdupq_n_u32(0x400u), rex_mant_), vnegq_s32(vreinterpretq_s32_u32(rex_sh_))),           \\
        vcleq_u32(rex_sh_, vdupq_n_u32(31u)));                                                                     \\
    const uint32x4_t rex_body_ = vbslq_u32(vcgtq_u32(rex_exp_, vdupq_n_u32(0x70u)), rex_norm_, rex_sub_);          \\
    const uint32x4_t rex_sign_ = vshrq_n_u32(vandq_u32(rex_u_, vdupq_n_u32(0x80000000u)), 16);                     \\
    const uint32x4_t rex_res_ = vorrq_u32(vbslq_u32(rex_sat_, vdupq_n_u32(0x7FFFu), rex_body_), rex_sign_);        \\
    (tmp).u32 = vgetq_lane_u32(rex_absu_, 0);                                                                      \\
    (vtmp).u8[0] = (uint8_t)vgetq_lane_u32(vbslq_u32(rex_sat_, vdupq_n_u32(0xFFu), rex_exp_), 0);                  \\
    (tmp).u16 = (uint16_t)vgetq_lane_u32(vbslq_u32(rex_sat_, vdupq_n_u32(0u), rex_mant_), 0);                      \\
    vst1_u16((dst).u16 + (half_off), vmovn_u32(rex_res_));                                                         \\
  } while (0)
#else
#define REX_VPKD3D_FLOAT16_4(dst, src, tmp, vtmp, half_off)                                                        \\
  do {                                                                                                             \\
    const uint32_t rex_in_[4] = {(src).u32[0], (src).u32[1], (src).u32[2], (src).u32[3]};                          \\
    for (int rex_i_ = 3; rex_i_ >= 0; --rex_i_) {                                                                  \\
      (tmp).u32 = rex_in_[rex_i_] & 0x7FFFFFFFu;                                                                   \\
      (vtmp).u8[0] = ((tmp).f32 != (tmp).f32) || ((tmp).f32 > 65504.0f)                                            \\
                         ? 0xFF                                                                                    \\
                         : (uint8_t)((rex_in_[rex_i_] & 0x7F800000u) >> 23);                                       \\
      (tmp).u16 = (vtmp).u8[0] != 0xFF ? (uint16_t)((rex_in_[rex_i_] & 0x007FE000u) >> 13) : 0x0;                  \\
      uint16_t rex_h_ = (vtmp).u8[0] != 0xFF                                                                       \\
                            ? ((vtmp).u8[0] > 0x70                                                                 \\
                                   ? (uint16_t)((((vtmp).u8[0] - 0x70) << 10) + (tmp).u16)                         \\
                                   : (0x71 - (vtmp).u8[0] > 31                                                     \\
                                          ? (uint16_t)0x0                                                          \\
                                          : (uint16_t)((0x400 + (tmp).u16) >> (0x71 - (vtmp).u8[0]))))             \\
                            : (uint16_t)0x7FFF;                                                                    \\
      rex_h_ |= (uint16_t)((rex_in_[rex_i_] & 0x80000000u) >> 16);                                                 \\
      (dst).u16[rex_i_ + (half_off)] = rex_h_;                                                                     \\
    }                                                                                                              \\
  } while (0)
#endif
#endif
''' + END
ANCHOR = '#define REX_LOAD_U8(x)'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--gen', required=True)
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--restore', action='store_true')
    a = ap.parse_args()
    pchs = glob.glob(os.path.join(a.gen, '*_pch.h'))
    if len(pchs) != 1:
        sys.exit('ERROR (post-codegen patch): vupkd3d_neon: no single *_pch.h in %s' % a.gen)
    files = sorted(glob.glob(os.path.join(a.gen, '*_recomp.*.cpp')))
    found = changed = short2 = f16u = f16p = 0
    for path in files:
        text = open(path, encoding='utf-8').read()
        if a.restore:
            new = MACRO_USE.sub(lambda m: ''.join('%svTemp.u32[%d] = %s.u8[%d] | 0x3F800000;\n' % (m.group(1), i, m.group(2), k)
                                                  for i, k in ((0, 3), (1, 0), (2, 1), (3, 2))), text)
            new = SHORT2_USE.sub(lambda m: SHORT2_LINES.format(m.group(1), m.group(2)), new)  # port 144
            new = F16_UNPACK_USE.sub(lambda m: F16_UNPACK_LINES.format(m.group(1), m.group(2), m.group(3)), new)
            new = F16_PACK_USE.sub(lambda m: _f16_pack_lines(m.group(1), m.group(2), m.group(3), int(m.group(4))), new)
        else:
            new, n = LANES.subn(lambda m: '%sREX_VUPKD3D_COLOR(vTemp, %s);\n' % (m.group(1), m.group(2)), text)
            found += n
            new, n = SHORT2.subn(lambda m: '%sREX_VUPKD3D_SHORT2(vTemp, temp, %s);\n' % (m.group(1), m.group(2)), new)
            short2 += n  # port 144
            new, n = F16_UNPACK.subn(
                lambda m: '%sREX_VUPKD3D_FLOAT16_4(%s, %s, temp, vTemp);\n' % (m.group(1), m.group(3), m.group(2)), new)
            f16u += n
            new, n = F16_PACK_0.subn(
                lambda m: '%sREX_VPKD3D_FLOAT16_4(%s, %s, temp, vTemp, 0);\n' % (m.group(1), m.group(3), m.group(2)), new)
            f16p += n
            new, n = F16_PACK_4.subn(
                lambda m: '%sREX_VPKD3D_FLOAT16_4(%s, %s, temp, vTemp, 4);\n' % (m.group(1), m.group(3), m.group(2)), new)
            f16p += n
        if new != text:
            changed += 1
            if not a.check:
                open(path, 'w', encoding='utf-8', newline='\n').write(new)
    pch = pchs[0]
    text = open(pch, encoding='utf-8').read()
    if MARKER in text:
        start = text.index(MARKER)
        text = text[:start] + text[text.index(END, start) + len(END):]
    if not a.restore:
        if ANCHOR not in text:
            sys.exit('ERROR (post-codegen patch): vupkd3d_neon: no %s in %s' % (ANCHOR, pch))
        text = text.replace(ANCHOR, MACROS + ANCHOR, 1)
    if not a.check and text != open(pch, encoding='utf-8').read():
        open(pch, 'w', encoding='utf-8', newline='\n').write(text)
    print('vupkd3d_neon: %s %d type-0, %d type-1 (NORMSHORT2), %d type-20 (FP16->FP32), %d pack-5,2 (FP32->FP16) sites in %d files' % (
        'restored' if a.restore else 'NEON forms at', found, short2, f16u, f16p, changed))


if __name__ == '__main__':
    main()
