// Stub Compilador returning minimal valid 1-program DKSH containers (magic 0x48534B44).
// Preserves vs_inputs = ~0u (valid SPH header with all generic attrs marked active) without invoking uam.

#include "fh1_dk_compilador.h"

#include <cstring>
#include <functional>

namespace fh1::deko {

struct Compilador::Datos {};

namespace {

std::vector<uint8_t> MakeStubDksh(bool vertices, const std::string& glsl, uint32_t vs_inputs = ~0u) {
  // Layout:
  //   0..23:  DkshHeader (magic, header_sz, control_sz, code_sz, programs_off, num_programs)
  //  24..47:  Program header (stage, sph_off_in_control, num_gprs, ..., per_warp_scratch_sz)
  //  48..127: SPH (10+ uint32 words; word 0: type=1 | (stage<<10), words 6..9: imap_generic_vector)
  // 128..383: Dummy shader code (256 bytes, aligned to DK_SHADER_CODE_ALIGNMENT)
  constexpr uint32_t kHeaderSz = 24;
  constexpr uint32_t kProgOff = 24;
  constexpr uint32_t kSphOff = 48;
  constexpr uint32_t kControlSz = 128;
  constexpr uint32_t kCodeSz = 256;

  std::vector<uint8_t> out(kControlSz + kCodeSz, 0);
  uint32_t hdr[6] = {0x48534B44u, kHeaderSz, kControlSz, kCodeSz, kProgOff, 1u};
  std::memcpy(out.data(), hdr, sizeof(hdr));

  uint32_t prog[6] = {vertices ? 0u : 4u, kSphOff, 32u, 0u, 0u, 0u};
  std::memcpy(out.data() + kProgOff, prog, sizeof(prog));

  uint32_t sph[10] = {};
  const uint32_t sph_stage = vertices ? 1u : 5u;
  sph[0] = 1u | (sph_stage << 10);
  if (vertices) {
    for (uint32_t a = 0; a < 32; ++a) {
      if (vs_inputs & (1u << a)) {
        sph[6 + a / 8] |= 0xFu << ((a % 8) * 4);
      }
    }
  }
  std::memcpy(out.data() + kSphOff, sph, sizeof(sph));
  // The text's hash in the control block: the command digest tells one variant of a shader from another by it.
  const uint64_t texto = std::hash<std::string>{}(glsl);
  std::memcpy(out.data() + kControlSz - sizeof(texto), &texto, sizeof(texto));
  return out;
}

}  // namespace

Compilador::Compilador() : datos_(std::make_unique<Datos>()) {}
Compilador::~Compilador() = default;

Compilador::Resultado Compilador::Compilar(bool vertices, std::string glsl) {
  Resultado r;
  r.ok = true;
  r.dksh = MakeStubDksh(vertices, glsl);
  return r;
}

void Compilador::Encolar(bool vertices, std::string glsl, Hecho hecho, bool /*urgente*/) {
  if (hecho) hecho(Compilar(vertices, std::move(glsl)));
}

Compilador::Resultado Compilador::CompilarGeometria(std::string glsl) {
  Resultado r;
  r.ok = true;
  r.dksh = MakeStubDksh(false, glsl);
  return r;
}

uint32_t Compilador::Pendientes() const { return 0; }

}  // namespace fh1::deko
