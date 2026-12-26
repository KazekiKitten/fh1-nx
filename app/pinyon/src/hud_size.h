#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace fh1nx::hud_size {

constexpr int kHudSizeMin = 80;
constexpr int kHudSizeMax = 150;
constexpr int kHudSizeStep = 10;
constexpr int kHudSizeDefault = 100;

// 947_HUD.bsg (Anark FGBkranA scene graph), verified against sub_82F274B8:
// node stride is 96 bytes; offsets +0 parent, +4 identity, +12/+16/+20 T, +36/+40/+44 S.
constexpr size_t kHudBsgHeaderSize = 48u;
constexpr size_t kHudBsgNodeStride = 96u;
constexpr uint32_t kHudBsgNodes = 927u;
constexpr uint32_t kHudBsgPool = 636u;
constexpr size_t kHudBsgSize =
    kHudBsgHeaderSize + kHudBsgNodes * kHudBsgNodeStride + 4u + kHudBsgPool * 5u;  // 92224

// Screen half-extents in 947_HUD's 1280x720 centered coordinate space (+y up).
constexpr float kScreenHalfHeight = 360.0f;

struct TargetNode {
  uint32_t index;
  uint32_t parent;
  uint32_t identity;
  float tx;
  float ty;
  float sx;
  float sy;
  float anchor_x;
  float anchor_y;
  float half_height;  // at scale 1.0, used to clamp bottom edge on screen
};

// GAUGE_ANALOG (id 49, parent HUD=17): 256x256 MainBackRing centered at (483, -233.3).
// TEXT_GEAR_ANALOG and TEXT_SPEED_UNIT_ANALOG (MPH / KM/H) are direct children.
// Bottom-right corner of the ring is (611, -361.3); anchor at (611, -360).
constexpr TargetNode kGaugeAnalog{
    21u, 17u, 49u, 483.0f, -233.3f, 1.0f, 1.0f, 611.0f, -360.0f, 128.0f};

// MATERIAL_VIEWPORT (id 2250, parent MINIMAP=922): 100x100 quad scaled 2.56x = 256x256
// centered at (-460, -120), bounds (-588, -248) .. (-332, +8).
// MiniMap's SatNavCommands bar spans to x=+435 and MODEL_VIEWPORT sits at (-512, +232)
// under STREND_MAPRENDERER, so both are intentionally left unchanged.
constexpr TargetNode kMinimapViewport{
    924u, 922u, 2250u, -460.0f, -120.0f, 2.56f, 2.56f, -588.0f, -248.0f, 128.0f};

struct ScaledTransform {
  float tx;
  float ty;
  float sx;
  float sy;
};

inline int ClampHudSize(int percent) {
  if (percent < kHudSizeMin) return kHudSizeMin;
  if (percent > kHudSizeMax) return kHudSizeMax;
  const int rounded = ((percent + kHudSizeStep / 2) / kHudSizeStep) * kHudSizeStep;
  return std::clamp(rounded, kHudSizeMin, kHudSizeMax);
}

inline ScaledTransform ScaleAroundAnchor(const TargetNode& node, float scale) {
  const float new_tx = node.anchor_x + (node.tx - node.anchor_x) * scale;
  float new_ty = node.anchor_y + (node.ty - node.anchor_y) * scale;
  const float min_ty = -kScreenHalfHeight + node.half_height * scale;
  if (new_ty < min_ty) new_ty = min_ty;
  return {new_tx, new_ty, node.sx * scale, node.sy * scale};
}

inline uint32_t ReadBeU32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

inline void WriteBeU32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24);
  p[1] = uint8_t(v >> 16);
  p[2] = uint8_t(v >> 8);
  p[3] = uint8_t(v);
}

inline float ReadBeF32(const uint8_t* p) {
  const uint32_t bits = ReadBeU32(p);
  float v = 0.0f;
  std::memcpy(&v, &bits, sizeof(v));
  return v;
}

inline void WriteBeF32(uint8_t* p, float v) {
  uint32_t bits = 0u;
  std::memcpy(&bits, &v, sizeof(bits));
  WriteBeU32(p, bits);
}

inline bool ApproxEq(float a, float b) { return std::fabs(a - b) <= 0.01f; }

inline size_t NodeOffset(uint32_t index) {
  return kHudBsgHeaderSize + static_cast<size_t>(index) * kHudBsgNodeStride;
}

inline bool MatchesNode(const uint8_t* data, const TargetNode& node) {
  const uint8_t* p = data + NodeOffset(node.index);
  return ReadBeU32(p + 0u) == node.parent && ReadBeU32(p + 4u) == node.identity &&
         ApproxEq(ReadBeF32(p + 12u), node.tx) && ApproxEq(ReadBeF32(p + 16u), node.ty) &&
         ApproxEq(ReadBeF32(p + 36u), node.sx) && ApproxEq(ReadBeF32(p + 40u), node.sy);
}

inline bool IsHudBsg(const uint8_t* data, size_t size) {
  if (!data || size != kHudBsgSize) return false;
  static constexpr uint8_t kHeader[16] = {
      0x01, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x18,
      'F',  'G',  'B',  'k',  'r',  'a',  'n',  'A',
  };
  if (std::memcmp(data, kHeader, sizeof(kHeader)) != 0) return false;
  if (ReadBeU32(data + 16u) != 2u || ReadBeU32(data + 32u) != 8u ||
      ReadBeU32(data + 36u) != kHudBsgNodes || ReadBeU32(data + 40u) != kHudBsgPool ||
      ReadBeU32(data + 44u) != kHudBsgNodes * kHudBsgNodeStride) {
    return false;
  }
  const size_t pool_len_offset = kHudBsgHeaderSize + kHudBsgNodes * kHudBsgNodeStride;
  if (ReadBeU32(data + pool_len_offset) != kHudBsgPool * 5u) return false;
  return MatchesNode(data, kGaugeAnalog) && MatchesNode(data, kMinimapViewport);
}

// Writes only the 4 BE floats (tx, ty, sx, sy) of GAUGE_ANALOG and MATERIAL_VIEWPORT.
// Returns false without touching data at 100% or if the buffer is not 947_HUD.bsg.
inline bool PatchHudBsg(uint8_t* data, size_t size, int percent) {
  const int clamped = ClampHudSize(percent);
  if (clamped == kHudSizeDefault) return false;
  if (!IsHudBsg(data, size)) return false;
  const float scale = static_cast<float>(clamped) / 100.0f;
  for (const TargetNode& node : {kGaugeAnalog, kMinimapViewport}) {
    const ScaledTransform t = ScaleAroundAnchor(node, scale);
    uint8_t* p = data + NodeOffset(node.index);
    WriteBeF32(p + 12u, t.tx);
    WriteBeF32(p + 16u, t.ty);
    WriteBeF32(p + 36u, t.sx);
    WriteBeF32(p + 40u, t.sy);
  }
  return true;
}

}  // namespace fh1nx::hud_size
