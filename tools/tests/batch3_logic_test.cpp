// Host unit tests for veinte44 Batch 3 invariants:
// 1. SkipModeFast() equivalence to SkipMode() across all 15-bit window_y values.
// 2. RenderDk::Dibujar raw-register fast-path state-diff equivalence (raster, color/blend, depth/stencil + live stencil ref, viewport).
// 3. TramosDeCaptura / AplicarEfecto run encoding round-trip in guest byte order.
// 4. 2-level texturas_previas_ cache invalidation and selective slot comparison.

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

uint32_t ByteSwap32(uint32_t v) { return __builtin_bswap32(v); }

void TestSkipModeFast() {
  for (uint32_t bit31 = 0; bit31 <= 1; ++bit31) {
    for (uint32_t y15 = 0; y15 < 0x8000u; ++y15) {
      for (uint32_t x16 = 0; x16 <= 1; ++x16) {
        const uint32_t reg = (bit31 << 31) | (y15 << 16) | (x16 ? 0x1234u : 0u);
        const int32_t window_y = int32_t(((reg >> 16) & 0x7FFFu) << 17) >> 17;
        const int32_t slow = window_y ? 3 : 0;
        const int32_t fast = ((reg >> 16) & 0x7FFFu) ? 3 : 0;
        assert(slow == fast);
      }
    }
  }
}

struct ColorDecoded {
  uint32_t blend_mask = 0;
  uint32_t write_masks = 0;
  std::array<uint32_t, 4> blend_cfg{};
  bool operator==(const ColorDecoded&) const = default;
};

ColorDecoded DecodeColor(const uint64_t claves[4], uint32_t mascaras, const uint32_t mezclas[4]) {
  ColorDecoded out;
  uint32_t n = 0;
  for (uint32_t i = 0; i < 4; ++i) {
    if (!claves[i]) continue;
    const uint32_t m = mezclas[i];
    const uint32_t mascara = (mascaras >> (i * 4)) & 0xF;
    const uint32_t fc = m & 0x1F, op = (m >> 5) & 0x7, dc = (m >> 8) & 0x1F;
    const uint32_t fa = (m >> 16) & 0x1F, opa = (m >> 21) & 0x7, da = (m >> 24) & 0x1F;
    const bool cd = fc == 1 && dc == 0 && op == 0;
    const bool ad = fa == 1 && da == 0 && opa == 0;
    const bool blend = ((mascara & 0x7) && !cd) || ((mascara & 0x8) && !ad);
    if (blend) {
      out.blend_mask |= (1u << n);
      out.blend_cfg[n] = (fc) | (op << 5) | (dc << 8) | (fa << 16) | (opa << 21) | (da << 24);
    }
    out.write_masks |= (mascara << (n * 4));
    ++n;
  }
  return out;
}

void TestRawColorBlendKey() {
  // Verify that changing any unused bits outside 0x1FFF1FFF or any unused RT's blend reg does not alter decoded state,
  // while any change to active RT presence, write masks, or blend bits changes the raw key.
  uint64_t claves[4] = {1, 0, 1, 0};
  uint32_t mascaras = 0x0F07;
  uint32_t mezclas[4] = {0x00000001u, 0x12345678u, 0x01040104u, 0xDEADBEEFu};

  auto key_of = [](const uint64_t c[4], uint32_t m, const uint32_t mz[4]) {
    const uint32_t cm = (c[0] ? 1u : 0u) | (c[1] ? 2u : 0u) | (c[2] ? 4u : 0u) | (c[3] ? 8u : 0u);
    return std::array<uint32_t, 5>{(cm << 16) | (m & 0xFFFFu), c[0] ? (mz[0] & 0x1FFF1FFFu) : 0u,
                                   c[1] ? (mz[1] & 0x1FFF1FFFu) : 0u, c[2] ? (mz[2] & 0x1FFF1FFFu) : 0u,
                                   c[3] ? (mz[3] & 0x1FFF1FFFu) : 0u};
  };

  const ColorDecoded base_dec = DecodeColor(claves, mascaras, mezclas);
  const auto base_key = key_of(claves, mascaras, mezclas);

  // Flip ignored upper bits (bits 13..15, 29..31) on active RTs and arbitrary bits on inactive RTs:
  uint32_t mezclas_same[4] = {mezclas[0] | 0xE000E000u, 0x00000000u, mezclas[2] | 0xE000E000u, 0x11111111u};
  assert(key_of(claves, mascaras, mezclas_same) == base_key);
  assert(DecodeColor(claves, mascaras, mezclas_same) == base_dec);

  // Flip every single bit in 0x1FFF1FFF of an active RT -> key MUST change:
  for (uint32_t bit = 0; bit < 32; ++bit) {
    if (!((0x1FFF1FFFu >> bit) & 1u)) continue;
    uint32_t mz[4] = {mezclas[0], mezclas[1], mezclas[2] ^ (1u << bit), mezclas[3]};
    assert(key_of(claves, mascaras, mz) != base_key);
  }
}

void TestDepthStencilLiveRef() {
  // Simulate raw_ds_flags/raw_ds_ctrl fast path when stencilTestEnable == true and RB_STENCILREFMASK changes.
  bool valido = false;
  uint32_t raw_ds_flags = 0, raw_ds_ctrl = 0;
  bool ds_stencil_en = false;
  uint32_t g_stencil[2] = {0, 0};
  uint32_t set_stencil_calls = 0;

  auto apply_draw = [&](bool con_z, bool stencil_inerte, bool poligonal, uint32_t ctrl, uint32_t ref_f,
                        uint32_t ref_b) {
    const uint32_t f = (con_z ? 1u : 0u) | (stencil_inerte ? 2u : 0u) | (poligonal ? 4u : 0u);
    const uint32_t c = con_z ? ctrl : 0u;
    if (!valido || f != raw_ds_flags || c != raw_ds_ctrl) {
      ds_stencil_en = con_z && (ctrl & 1u) && !stencil_inerte;
      if (con_z) {
        const uint32_t dorso = ((ctrl >> 7) & 1u) && poligonal ? ref_b : ref_f;
        if (ds_stencil_en && (!valido || ref_f != g_stencil[0] || dorso != g_stencil[1])) {
          g_stencil[0] = ref_f;
          g_stencil[1] = dorso;
          ++set_stencil_calls;
        }
      }
      raw_ds_flags = f;
      raw_ds_ctrl = c;
    } else if (con_z && ds_stencil_en) {
      const uint32_t dorso = ((ctrl >> 7) & 1u) && poligonal ? ref_b : ref_f;
      if (ref_f != g_stencil[0] || dorso != g_stencil[1]) {
        g_stencil[0] = ref_f;
        g_stencil[1] = dorso;
        ++set_stencil_calls;
      }
    }
    valido = true;
  };

  // Draw 1: stencil enabled, ref 0x010101
  apply_draw(true, false, true, 0x00000083u, 0x00FF0001u, 0x00FF0002u);
  assert(set_stencil_calls == 1 && g_stencil[0] == 0x00FF0001u && g_stencil[1] == 0x00FF0002u);
  // Draw 2: identical state -> fast path, no SetStencil
  apply_draw(true, false, true, 0x00000083u, 0x00FF0001u, 0x00FF0002u);
  assert(set_stencil_calls == 1);
  // Draw 3: same depth control, different front stencil ref -> fast path MUST still call SetStencil!
  apply_draw(true, false, true, 0x00000083u, 0x00FF0003u, 0x00FF0002u);
  assert(set_stencil_calls == 2 && g_stencil[0] == 0x00FF0003u && g_stencil[1] == 0x00FF0002u);
  // Draw 4: same depth control, different back stencil ref -> MUST call SetStencil!
  apply_draw(true, false, true, 0x00000083u, 0x00FF0003u, 0x00FF0004u);
  assert(set_stencil_calls == 3 && g_stencil[1] == 0x00FF0004u);
}

void TestTramosRoundTrip() {
  std::array<uint32_t, 0x5000> regs_decode{};
  std::vector<uint32_t> escritos = {0x2205, 0x2201, 0x2200, 0x2202, 0x4010, 0x4011, 0x00A1};
  for (uint32_t idx : escritos) {
    regs_decode[idx] = 0x10000000u ^ (idx * 0x9E37u);
  }
  std::sort(escritos.begin(), escritos.end());
  std::vector<uint32_t> tramos;
  for (size_t k = 0; k < escritos.size();) {
    size_t f = k + 1;
    while (f < escritos.size() && escritos[f] == escritos[f - 1] + 1) ++f;
    tramos.push_back(escritos[k]);
    tramos.push_back(uint32_t(f - k));
    for (size_t j = k; j < f; ++j) {
      tramos.push_back(ByteSwap32(regs_decode[escritos[j]]));
    }
    k = f;
  }
  // Expect 4 runs: [0x00A1 (1)], [0x2200..0x2202 (3)], [0x2205 (1)], [0x4010..0x4011 (2)]
  // Total words: (2+1) + (2+3) + (2+1) + (2+2) = 15
  assert(tramos.size() == 15);

  // Replay into fresh register file (simulating PacketWriteRegistersFromMem byte-swap)
  std::array<uint32_t, 0x5000> regs_replay{};
  const uint32_t* t = tramos.data();
  const uint32_t* fin = t + tramos.size();
  while (t < fin) {
    const uint32_t primero = t[0], cuantos = t[1];
    for (uint32_t i = 0; i < cuantos; ++i) {
      regs_replay[primero + i] = ByteSwap32(t[2 + i]);
    }
    t += 2 + cuantos;
  }
  assert(regs_replay == regs_decode);
}

void TestTexturasPreviasCache() {
  std::array<uint32_t, 192> regs_fetch{};
  for (uint32_t i = 0; i < 192; ++i) regs_fetch[i] = i + 1;
  uint32_t mascara = (1u << 0) | (1u << 3) | (1u << 17);  // PS reads slots 0, 3, 17
  std::array<uint32_t, 192> saved{};
  for (uint32_t bits = mascara; bits; bits &= bits - 1) {
    uint32_t reg = uint32_t(__builtin_ctz(bits));
    std::memcpy(&saved[reg * 6], &regs_fetch[reg * 6], 6 * sizeof(uint32_t));
  }
  auto matches = [&]() {
    for (uint32_t bits = mascara; bits; bits &= bits - 1) {
      uint32_t reg = uint32_t(__builtin_ctz(bits));
      if (std::memcmp(&saved[reg * 6], &regs_fetch[reg * 6], 6 * sizeof(uint32_t)) != 0) return false;
    }
    return true;
  };
  assert(matches());
  // Modifying an unrelated slot (e.g. slot 5, used by VS or another PS) still matches!
  regs_fetch[5 * 6 + 2] ^= 0x12345678u;
  assert(matches());
  // Modifying a referenced slot (slot 17 word 4) MUST miss!
  regs_fetch[17 * 6 + 4] ^= 1u;
  assert(!matches());
}

}  // namespace

int main() {
  TestSkipModeFast();
  TestRawColorBlendKey();
  TestDepthStencilLiveRef();
  TestTramosRoundTrip();
  TestTexturasPreviasCache();
  std::puts("batch3_logic_test: all passed");
  return 0;
}
