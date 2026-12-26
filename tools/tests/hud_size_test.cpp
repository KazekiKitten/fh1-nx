#include "hud_size.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

using namespace fh1nx::hud_size;

std::vector<uint8_t> MakeSyntheticHudBsg(const HudBsgLayout& layout) {
  std::vector<uint8_t> bsg(layout.Size(), 0);
  const uint8_t header[16] = {
      0x01, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x18,
      'F',  'G',  'B',  'k',  'r',  'a',  'n',  'A',
  };
  std::memcpy(bsg.data(), header, sizeof(header));
  WriteBeU32(bsg.data() + 16u, 2u);
  WriteBeU32(bsg.data() + 32u, 8u);
  WriteBeU32(bsg.data() + 36u, layout.nodes);
  WriteBeU32(bsg.data() + 40u, layout.pool);
  WriteBeU32(bsg.data() + 44u, layout.nodes * static_cast<uint32_t>(kHudBsgNodeStride));
  WriteBeU32(bsg.data() + kHudBsgHeaderSize + static_cast<size_t>(layout.nodes) * kHudBsgNodeStride,
             layout.pool * 5u);
  for (const TargetNode& node : {layout.gauge, layout.minimap}) {
    uint8_t* p = bsg.data() + NodeOffset(node.index);
    WriteBeU32(p + 0u, node.parent);
    WriteBeU32(p + 4u, node.identity);
    WriteBeF32(p + 12u, node.tx);
    WriteBeF32(p + 16u, node.ty);
    WriteBeF32(p + 36u, node.sx);
    WriteBeF32(p + 40u, node.sy);
  }
  return bsg;
}

bool Near(float a, float b) { return std::fabs(a - b) <= 0.01f; }

void TestLayout(const HudBsgLayout& layout) {
  assert(IsHudBsgSize(layout.Size()));
  const std::vector<uint8_t> stock = MakeSyntheticHudBsg(layout);
  assert(IsHudBsg(stock.data(), stock.size()));
  assert(!IsHudBsg(stock.data(), stock.size() - 1));
  {
    auto bad = stock;
    bad[8] = 'X';
    assert(!IsHudBsg(bad.data(), bad.size()));
    assert(!PatchHudBsg(bad.data(), bad.size(), 120));
  }
  {
    auto bad = stock;
    WriteBeU32(bad.data() + NodeOffset(layout.gauge.index) + 4u, 999u);
    assert(!IsHudBsg(bad.data(), bad.size()));
    assert(!PatchHudBsg(bad.data(), bad.size(), 120));
  }
  {
    auto bad = stock;
    WriteBeU32(bad.data() + NodeOffset(layout.minimap.index) + 4u, 999u);
    assert(!IsHudBsg(bad.data(), bad.size()));
    assert(!PatchHudBsg(bad.data(), bad.size(), 120));
  }

  // 100% writes nothing at all.
  {
    auto copy = stock;
    assert(!PatchHudBsg(copy.data(), copy.size(), 100));
    assert(copy == stock);
  }

  // 150% changes only the 32 target float bytes across the entire file.
  {
    auto patched = stock;
    assert(PatchHudBsg(patched.data(), patched.size(), 150));
    size_t changed = 0;
    for (size_t i = 0; i < stock.size(); ++i) {
      if (patched[i] != stock[i]) {
        const size_t g = NodeOffset(layout.gauge.index);
        const size_t m = NodeOffset(layout.minimap.index);
        const bool in_target =
            (i >= g + 12u && i < g + 20u) || (i >= g + 36u && i < g + 44u) ||
            (i >= m + 12u && i < m + 20u) || (i >= m + 36u && i < m + 44u);
        assert(in_target);
        ++changed;
      }
    }
    assert(changed > 0 && changed <= 32);
    const uint8_t* g = patched.data() + NodeOffset(layout.gauge.index);
    assert(Near(ReadBeF32(g + 12u), 419.0f));
    assert(Near(ReadBeF32(g + 16u), -168.0f));
    assert(Near(ReadBeF32(g + 36u), 1.5f));
    assert(Near(ReadBeF32(g + 40u), 1.5f));
    const uint8_t* m = patched.data() + NodeOffset(layout.minimap.index);
    assert(Near(ReadBeF32(m + 12u), -396.0f));
    assert(Near(ReadBeF32(m + 16u), -56.0f));
    assert(Near(ReadBeF32(m + 36u), 3.84f));
    assert(Near(ReadBeF32(m + 40u), 3.84f));
  }
}

}  // namespace

int main() {
  // Clamping and step rounding.
  assert(ClampHudSize(50) == 80);
  assert(ClampHudSize(80) == 80);
  assert(ClampHudSize(94) == 90);
  assert(ClampHudSize(95) == 100);
  assert(ClampHudSize(100) == 100);
  assert(ClampHudSize(145) == 150);
  assert(ClampHudSize(194) == 190);
  assert(ClampHudSize(195) == 200);
  assert(ClampHudSize(200) == 200);
  assert(ClampHudSize(250) == 200);

  // Anchor math for 80%..200%.
  for (int pct : {80, 100, 120, 150, 200}) {
    const float s = pct / 100.0f;
    const ScaledTransform g = ScaleAroundAnchor(kGaugeAnalog, s);
    assert(Near(g.sx, s) && Near(g.sy, s));
    assert(Near(g.tx + 128.0f * s, 611.0f));
    assert(g.ty - 128.0f * s >= -kScreenHalfHeight - 0.01f);
    assert(g.ty + 128.0f * s <= kScreenHalfHeight + 0.01f);

    const ScaledTransform m = ScaleAroundAnchor(kMinimapViewport, s);
    assert(Near(m.sx, 2.56f * s) && Near(m.sy, 2.56f * s));
    assert(Near(m.tx - 128.0f * s, -588.0f));
    assert(Near(m.ty - 128.0f * s, -248.0f));
    assert(m.tx + 128.0f * s <= 640.0f);
    assert(m.ty + 128.0f * s <= kScreenHalfHeight);
    assert(m.tx + 128.0f * s < g.tx - 128.0f * s);
  }

  assert(!IsHudBsgSize(0));
  assert(kHudBsgBase.Size() == 92224u);
  assert(kHudBsgTu4.Size() == 108850u);
  TestLayout(kHudBsgBase);
  TestLayout(kHudBsgTu4);

  std::printf("hud_size_test: ok\n");
  return 0;
}
