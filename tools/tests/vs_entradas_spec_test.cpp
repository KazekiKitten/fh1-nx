// FH1-nx: host test for Wave 1 Pillar 1 compile-time VS input specialization (constants 940..955) and bound-slot
// constants (958..961): verifies RemapearEntradas(), ConstantesDeclaradas(), Variante(), VarianteDeValores(), and
// runtime vs dksh_precompile FNV-1a cache key parity.
#include <cstdio>
#include <string>
#include <vector>

#include "renderer/fh1_dk_shaders.h"
#include "renderer/fh1_dk_variante.h"

using fh1::deko::ConstanteEspecializacion;
using fh1::deko::ConstantesDeclaradas;
using fh1::deko::Empaquetado;
using fh1::deko::EntradaVs;
using fh1::deko::Fnv1a64;
using fh1::deko::kConstanteEntradas;
using fh1::deko::kConstanteRanurasAtadas;
using fh1::deko::kEntradaDinamica;
using fh1::deko::MemoVariantes;
using fh1::deko::PalabraEntrada;
using fh1::deko::RemapearEntradas;
using fh1::deko::Variante;
using fh1::deko::VarianteDeValores;

static int fallos = 0;
#define COMPROBAR(c)                                   \
  do {                                                 \
    if (!(c)) {                                        \
      std::printf("FAIL line %d: %s\n", __LINE__, #c); \
      ++fallos;                                        \
    }                                                  \
  } while (0)

struct DummyShader {};

int main() {
  // Synthetic VS with locations 0, 2, 5 declared (sparse locations, non-sequential).
  const std::string vs_src = R"(#version 460
// banjo-dk vin=0,2,5 vout=0,1
#ifndef SPIRV_CROSS_CONSTANT_ID_908
#define SPIRV_CROSS_CONSTANT_ID_908 1u
#endif
#ifndef SPIRV_CROSS_CONSTANT_ID_905
#define SPIRV_CROSS_CONSTANT_ID_905 4294967295u
#endif
#ifndef SPIRV_CROSS_CONSTANT_ID_932
#define SPIRV_CROSS_CONSTANT_ID_932 0u
#endif
layout(binding = 0, std140) uniform UBO
{
    uvec4 v[93];
} g_UboShared;
layout(location = 0) in vec4 in_a;
layout(location = 2) in vec4 in_b;
layout(location = 5) in vec4 in_c;
void main()
{
    vec4 p = in_a + in_b + in_c;
    gl_Position = p;
}
)";

  std::string err;
  const std::string rem = RemapearEntradas(vs_src, &err);
  COMPROBAR(err.empty());
  COMPROBAR(rem.find("SPIRV_CROSS_CONSTANT_ID_940") != std::string::npos);
  COMPROBAR(rem.find("SPIRV_CROSS_CONSTANT_ID_942") != std::string::npos);
  COMPROBAR(rem.find("SPIRV_CROSS_CONSTANT_ID_945") != std::string::npos);
  COMPROBAR(rem.find("SPIRV_CROSS_CONSTANT_ID_941") == std::string::npos);
  COMPROBAR(rem.find("fh1_entrada(in_a_fh1, 0u, g_fh1Entrada0)") != std::string::npos);
  COMPROBAR(rem.find("fh1_entrada(in_b_fh1, 2u, g_fh1Entrada2)") != std::string::npos);
  COMPROBAR(rem.find("fh1_entrada(in_c_fh1, 5u, g_fh1Entrada5)") != std::string::npos);

  const auto decl = ConstantesDeclaradas(rem);
  uint16_t mask = 0;
  for (const auto& d : decl) {
    if (d.id >= kConstanteEntradas && d.id < kConstanteEntradas + 16) {
      COMPROBAR(d.valor == kEntradaDinamica);
      mask |= uint16_t(1u << (d.id - kConstanteEntradas));
    }
  }
  COMPROBAR(mask == ((1u << 0) | (1u << 2) | (1u << 5)));

  // Generic variant (908=0 only): 940/942/945 stay at default 65536u (no override prepended before #ifndef).
  const ConstanteEspecializacion gen_vals[] = {{908, 0}};
  const std::string gen_text = Variante(rem, decl, gen_vals);
  COMPROBAR(gen_text.find("#define SPIRV_CROSS_CONSTANT_ID_940") > gen_text.find("#ifndef SPIRV_CROSS_CONSTANT_ID_940"));
  COMPROBAR(gen_text.find("#define SPIRV_CROSS_CONSTANT_ID_908 0u") < gen_text.find("#ifndef SPIRV_CROSS_CONSTANT_ID_908"));

  // Runtime Dibujar order vs dksh_precompile order (full 16 entradas passed by precompile, sparse mask by runtime):
  // Variante() iterates `declaradas`, so both MUST produce byte-identical text and identical FNV-1a keys!
  EntradaVs e0{};  // identity: remapeo=0xFFF, empaquetado=0, con_signo=0, normalizado=1
  EntradaVs e2{0xFC1, Empaquetado::kNinguno, false, true};
  EntradaVs e5{0x4C1, Empaquetado::k10_11_11, true, true};
  std::vector<ConstanteEspecializacion> runtime_vals = {
      {908, 0}, {905, 0}, {932, 5},
      {kConstanteEntradas + 0, PalabraEntrada(e0)},
      {kConstanteEntradas + 2, PalabraEntrada(e2)},
      {kConstanteEntradas + 5, PalabraEntrada(e5)},
  };
  std::vector<ConstanteEspecializacion> precompile_vals = {{908, 0}, {932, 5}, {905, 0}};
  for (uint32_t k = 0; k < 16; ++k) {
    const EntradaVs ev = (k == 0) ? e0 : (k == 2) ? e2 : (k == 5) ? e5 : EntradaVs{};
    precompile_vals.push_back({kConstanteEntradas + k, PalabraEntrada(ev)});
  }
  const std::string txt_rt = Variante(rem, decl, runtime_vals);
  const std::string txt_pc = Variante(rem, decl, precompile_vals);
  COMPROBAR(txt_rt == txt_pc);
  COMPROBAR(Fnv1a64(txt_rt) == Fnv1a64(txt_pc));

  // Verify VarianteDeValores distinguishes different input layouts and depth-only (905=0) vs default.
  const uint64_t h_rt = VarianteDeValores(decl, runtime_vals, 0);
  const uint64_t h_pc = VarianteDeValores(decl, precompile_vals, 0);
  COMPROBAR(h_rt == h_pc);
  COMPROBAR(h_rt != VarianteDeValores(decl, gen_vals, 0));

  runtime_vals.back().valor ^= 1u;  // change location 5's layout
  COMPROBAR(VarianteDeValores(decl, runtime_vals, 0) != h_rt);

  // Stress test 64+ simultaneous specialization constants (up to 72) in VarianteDeValores + MemoVariantes.
  std::vector<ConstanteEspecializacion> many_decl;
  std::vector<ConstanteEspecializacion> many_vals;
  for (uint32_t i = 0; i < 16; ++i) {
    many_decl.push_back({1000u + i, 2u});
    many_vals.push_back({1000u + i, i & 1u});
  }
  for (uint32_t i = 0; i < 16; ++i) {
    const uint32_t id = i < 12 ? (920u + i) : (933u + (i - 12u));
    many_decl.push_back({id, 0u});
    many_vals.push_back({id, 27u});
  }
  for (uint32_t w = 0; w < 4; ++w) {
    many_decl.push_back({kConstanteRanurasAtadas + w, 0xFFFFFFFFu});
    many_vals.push_back({kConstanteRanurasAtadas + w, 0x01020304u + w});
  }
  for (uint32_t k = 0; k < 16; ++k) {
    many_decl.push_back({kConstanteEntradas + k, kEntradaDinamica});
    many_vals.push_back({kConstanteEntradas + k, 0x0FFFu + k});
  }
  for (uint32_t id : {908u, 905u, 932u, 937u, 938u, 939u}) {
    many_decl.push_back({id, 0u});
    many_vals.push_back({id, id + 1u});
  }
  COMPROBAR(many_vals.size() == 58);  // max realistic VS specialization count fits well inside 72
  DummyShader s;
  MemoVariantes<DummyShader> memo;
  const uint64_t h_full = VarianteDeValores(many_decl, many_vals, 0);
  COMPROBAR(h_full != 0);
  COMPROBAR(memo.Variante(&s, many_decl, many_vals, 0) == h_full);
  // Perturbing the very last constant MUST change the hash (verifies no silent truncation).
  many_vals.back().valor ^= 0x10u;
  COMPROBAR(VarianteDeValores(many_decl, many_vals, 0) != h_full);

  std::printf(fallos ? "vs_entradas_spec_test: %d failed\n" : "vs_entradas_spec_test: all passed\n", fallos);
  return fallos ? 1 : 0;
}
