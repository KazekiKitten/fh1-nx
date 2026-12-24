// FH1-nx - Switch 2: dk_h2op for uam2rt. The Switch 1's uam has it as a built-in (thirdparty/uam/PATCHES.md, patch 15:
// one Maxwell half-precision instruction on two halves packed in a uint); here the same operation in plain GLSL, with
// the constant `ctl` folded by the compiler. Not here: the compare (kind 3), which no shader uses.
// tools/switch2/shaders/ampere_shaders.py reads the text between the R"( )" too: both must compile the same source.
#pragma once

namespace fh1::deko {
inline constexpr char kGlslH2op[] = R"(
vec2 dk_h2src_(uint s, uint v) {
  if (s == 1u) return vec2(uintBitsToFloat(v));
  vec2 h = unpackHalf2x16(v);
  return s == 2u ? h.xx : (s == 3u ? h.yy : h);
}
uint dk_h2op(uint ctl, uint a, uint b, uint c) {
  if ((ctl & 0x8000u) != 0u) return packHalf2x16(vec2(uintBitsToFloat(a), uintBitsToFloat(b)));
  uint kind = ctl & 3u;
  vec2 x = dk_h2src_((ctl >> 2) & 3u, a), y = dk_h2src_((ctl >> 4) & 3u, b), r;
  if (kind != 2u && (ctl & 0x100u) != 0u) x = abs(x);
  if (kind != 2u && (ctl & 0x200u) != 0u) y = abs(y);
  if ((ctl & 0x40u) != 0u) x = -x;
  if ((ctl & 0x80u) != 0u) y = -y;
  if (kind == 0u) {
    r = x + y;
  } else if (kind == 1u) {
    r = x * y;
  } else {
    vec2 z = dk_h2src_((ctl >> 10) & 3u, c);
    r = x * y + ((ctl & 0x1000u) != 0u ? -z : z);
  }
  if ((ctl & 0x10000u) != 0u) r = clamp(r, 0.0, 1.0);
  return (ctl & 0x4000u) != 0u ? floatBitsToUint(r.x) : packHalf2x16(r);
}
)";
}  // namespace fh1::deko
