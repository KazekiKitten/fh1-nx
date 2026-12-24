// FH1-nx (fh1_dk_recorte_faros): no pixel a headlight lights may fall outside RectanguloFaro's rectangle or depth bounds.
// Random lights and cameras; the shader's own arithmetic (PS 032DEA5937773AFF) decides what is lit. The function is the
// renderer's, cut out of fh1_dk_dibujos.cpp by run_faros_test.sh. With a file of lights (16 registers c0-c7 a line of
// 32 floats) as argument, those are tried instead of random ones.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

static constexpr uint32_t kRegConstantesPs = 0x4400;
static float Flotante(uint32_t v) { return std::bit_cast<float>(v); }
namespace gr {
constexpr uint32_t XE_GPU_REG_PA_CL_VTE_CNTL = 0x2206, XE_GPU_REG_PA_CL_VPORT_XSCALE = 0x210F,
                   XE_GPU_REG_PA_CL_VPORT_XOFFSET = 0x2110, XE_GPU_REG_PA_CL_VPORT_YSCALE = 0x2111,
                   XE_GPU_REG_PA_CL_VPORT_YOFFSET = 0x2112;
}
#include "rectangulo_faro.inc"

int main(int argc, char** argv) {
  std::mt19937 azar(7);
  auto entre = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(azar); };
  std::vector<uint32_t> r(0x5000);
  auto poner = [&](uint32_t reg, float v) { r[reg] = std::bit_cast<uint32_t>(v); };
  r[gr::XE_GPU_REG_PA_CL_VTE_CNTL] = 0x43F;
  poner(gr::XE_GPU_REG_PA_CL_VPORT_XSCALE, 640), poner(gr::XE_GPU_REG_PA_CL_VPORT_XOFFSET, 640);
  poner(gr::XE_GPU_REG_PA_CL_VPORT_YSCALE, -360), poner(gr::XE_GPU_REG_PA_CL_VPORT_YOFFSET, 360);
  std::vector<std::vector<float>> luces;
  if (argc > 1) {
    std::FILE* f = std::fopen(argv[1], "r");
    std::vector<float> l(32);
    for (int n = 0; f && std::fscanf(f, "%f", &l[n]) == 1;) {
      if (++n == 32) luces.push_back(l), n = 0;
    }
  }
  const bool reales = !luces.empty();
  uint64_t iluminados = 0, fuera_rect = 0, fuera_z = 0, sin_rect = 0, z_utiles = 0;
  const size_t n_luces = reales ? luces.size() : 4000;
  for (size_t n = 0; n < n_luces; ++n) {
    float c[8][4] = {};
    if (reales) {
      std::memcpy(c, luces[n].data(), sizeof(c));
    } else {
      const float cerca_camara = n % 5 ? 0.3f : 0.1f, kx = entre(0.5f, 1.3f);
      c[0][0] = -kx, c[0][1] = -kx * 0.5625f, c[0][2] = 1.0f + cerca_camara / 20000.0f, c[0][3] = cerca_camara;
      const float a = entre(-3.14f, 3.14f), b = entre(-0.4f, 0.4f), g = entre(-0.2f, 0.2f);
      const float ca = cosf(a), sa = sinf(a), cb = cosf(b), sb = sinf(b), cg = cosf(g), sg = sinf(g);
      const float m[3][3] = {{ca * cg + sa * sb * sg, -ca * sg + sa * sb * cg, sa * cb},
                             {cb * sg, cb * cg, -sb},
                             {-sa * cg + ca * sb * sg, sa * sg + ca * sb * cg, ca * cb}};
      const float rango = n % 4 ? 25.0f : 60.0f, lejos = n % 3 ? 20.0f : 300.0f;
      const float t[3] = {entre(-lejos, lejos), entre(-10, 10), entre(-lejos, lejos)};
      for (int k = 0; k < 3; ++k) c[3][k] = m[0][k], c[2][k] = m[1][k], c[4][k] = m[2][k];
      c[3][3] = t[0], c[2][3] = t[1], c[4][3] = t[2];
      c[5][0] = 3.3333333f, c[5][1] = 0.45454544f, c[5][3] = 1.5f, c[6][1] = 1.0f / rango;
    }
    for (int i = 0; i < 8; ++i)
      for (int k = 0; k < 4; ++k) poner(kRegConstantesPs + i * 4 + k, c[i][k]);
    float rect[4], z[2] = {};
    MotivoRecorteFaro motivo;
    if (!RectanguloFaro(r.data(), rect, z, motivo)) {
      ++sin_rect;
      continue;
    }
    z_utiles += z[0] > 0.0f || z[1] < 1.0f;
    for (int i = 0; i < 4000; ++i) {
      // A point of the light's cone, to view space (the rotation's inverse is its transpose), to a pixel and a D24 depth.
      const float lz = entre(1.5f, 1.0f / c[6][1]), lx = entre(-lz, lz) / c[5][1], ly = entre(-lz, lz) / c[5][0];
      const float p[3] = {lx - c[3][3], ly - c[2][3], lz - c[4][3]};
      float v[3];
      for (int k = 0; k < 3; ++k) v[k] = c[3][k] * p[0] + c[2][k] * p[1] + c[4][k] * p[2];
      if (v[2] < c[0][3]) continue;
      const int px = int(std::floor((v[0] / (v[2] * c[0][0]) + c[1][0]) * 640 + 640));
      const int py = int(std::floor((v[1] / (v[2] * c[0][1]) + c[1][1]) * -360 + 360));
      const double d_real = double(c[0][3]) / v[2] + 1.0 - c[0][2];
      if (px < 0 || px >= 1280 || py < 0 || py >= 720 || d_real < 0 || d_real > 1) continue;
      const float d = float(std::round(d_real * 16777215.0) / 16777215.0);
      // The shader (its pixel centres are at the guest's integers).
      const float nx = float(px) / 640 - 1, ny = 1 - float(py) / 360;
      const float vz = c[0][3] * (1.0f / (c[0][2] - (1.0f - d)));
      const float vx = vz * (nx - c[1][0]) * c[0][0], vy = vz * (ny - c[1][1]) * c[0][1];
      const float Lx = c[3][0] * vx + c[3][1] * vy + c[3][2] * vz + c[3][3];
      const float Ly = c[2][0] * vx + c[2][1] * vy + c[2][2] * vz + c[2][3];
      const float Lz = c[4][0] * vx + c[4][1] * vy + c[4][2] * vz + c[4][3];
      // Half a cookie texel (256x128) beyond its edge still filters into it.
      if (!(Lz > c[5][3]) || std::fabs(Lx * c[5][1]) > Lz * (1 + 1.0f / 256) ||
          std::fabs(Ly * c[5][0]) > Lz * (1 + 1.0f / 128) || std::sqrt(Lx * Lx + Ly * Ly + Lz * Lz) * c[6][1] >= 1) {
        continue;
      }
      ++iluminados;
      fuera_rect += px < rect[0] || px >= rect[2] || py < rect[1] || py >= rect[3];
      fuera_z += d < z[0] || d > z[1];
    }
  }
  const bool bien = iluminados > 1000 && !fuera_rect && !fuera_z && z_utiles;
  std::printf("faros_test: %zu lights (%llu without rectangle, %llu with useful depth bounds), %llu lit samples, %llu "
              "outside the rectangle, %llu outside the depth bounds: %s\n",
              n_luces, (unsigned long long)sin_rect, (unsigned long long)z_utiles, (unsigned long long)iluminados,
              (unsigned long long)fuera_rect, (unsigned long long)fuera_z, bien ? "passed" : "FAILED");
  return bien ? 0 : 1;
}
