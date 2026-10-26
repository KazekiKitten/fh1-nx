// FH1-nx replay NRO: the deko3d core alone (prueba_nucleo.h).

#include "prueba_nucleo.h"

#include <deko3d.h>

#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include <rex/logging.h>

#include "fh1_dk_shaders.h"
#include "nfsmw_dk_compilador.h"
#include "nfsmw_dk_nucleo.h"

namespace fh1::replay {

namespace {

constexpr uint32_t kBytesImagenes = 32u << 20;
constexpr uint32_t kBytesCodigo = 2u << 20;  // FH1's shadow VS is 68 KB
constexpr uint32_t kBytesComandos = 256u << 10;
constexpr uint32_t kBytesDatos = 64u << 20;
constexpr uint32_t kBytesUniformes = 64u << 10;  // zeroed: the game's VS and shared UBOs (bindings 0 and 2)  // the storage buffer (the renderer's address window is the upload ring)

// A full-screen-ish quad from gl_VertexID alone (no vertex state): 0..3 are the corners, any primitive.
constexpr char kVsSimple[] = R"(#version 460
void main() {
  vec2 p = vec2(float(gl_VertexID & 1) * 2.0 - 1.0, float((gl_VertexID >> 1) & 1) * 2.0 - 1.0);
  gl_Position = vec4(p * 0.5, 0.5, 1.0);
}
)";

// As FH1's vertex shaders fetch their vertices: from a storage buffer at binding 15, at an index from a uniform-free
// expression; `desplazamiento` is replaced with the word index the test reads at.
constexpr char kVsDatos[] = R"(#version 460
layout(binding = 15, std430) readonly buffer Ventana { uint d[]; } ventana;
void main() {
  uint v = ventana.d[uint(gl_VertexID) + DESPLAZAMIENTO];
  vec2 p = vec2(float(gl_VertexID & 1) * 2.0 - 1.0, float((gl_VertexID >> 1) & 1) * 2.0 - 1.0);
  gl_Position = vec4(p * 0.5 + vec2(float(v & 1u) * 1e-6), 0.5, 1.0);
}
)";

// FH1's vertex shaders' outputs: 24 vec4, a vec2 and a float (locations 0..25).
constexpr char kVsSalidas[] = R"(#version 460
layout(location = 0) out vec4 o0; layout(location = 1) out vec4 o1; layout(location = 2) out vec4 o2;
layout(location = 3) out vec4 o3; layout(location = 4) out vec4 o4; layout(location = 5) out vec4 o5;
layout(location = 6) out vec4 o6; layout(location = 7) out vec4 o7; layout(location = 8) out vec4 o8;
layout(location = 9) out vec4 o9; layout(location = 10) out vec4 o10; layout(location = 11) out vec4 o11;
layout(location = 12) out vec4 o12; layout(location = 13) out vec4 o13; layout(location = 14) out vec4 o14;
layout(location = 15) out vec4 o15; layout(location = 16) out vec4 o16; layout(location = 17) out vec4 o17;
layout(location = 18) out vec4 o18; layout(location = 19) out vec4 o19; layout(location = 20) out vec4 o20;
layout(location = 21) out vec4 o21; layout(location = 22) out vec4 o22; layout(location = 23) out vec4 o23;
layout(location = 24) out vec2 o24; layout(location = 25) out float o25;
void main() {
  vec2 p = vec2(float(gl_VertexID & 1) * 2.0 - 1.0, float((gl_VertexID >> 1) & 1) * 2.0 - 1.0);
  vec4 v = vec4(p, 0.0, 1.0);
  o0 = v; o1 = v; o2 = v; o3 = v; o4 = v; o5 = v; o6 = v; o7 = v; o8 = v; o9 = v; o10 = v; o11 = v;
  o12 = v; o13 = v; o14 = v; o15 = v; o16 = v; o17 = v; o18 = v; o19 = v; o20 = v; o21 = v; o22 = v; o23 = v;
  o24 = p; o25 = 1.0;
  gl_Position = vec4(p * 0.5, 0.5, 1.0);
}
)";

constexpr char kPsColor[] = R"(#version 460
layout(location = 0) out vec4 c;
void main() { c = vec4(1.0, 0.0, 0.0, 1.0); }
)";

constexpr char kPsSalidas[] = R"(#version 460
layout(location = 0) in vec4 i0; layout(location = 23) in vec4 i23; layout(location = 24) in vec2 i24;
layout(location = 0) out vec4 c;
void main() { c = i0 + i23 + vec4(i24, 0.0, 0.0); }
)";

constexpr char kPsVacio[] = "#version 460\nvoid main() {}\n";

class Banco {
 public:
  Banco(nfsmw::deko::Dispositivo& disp, nfsmw::deko::Compilador& compilador)
      : disp_(disp), compilador_(compilador) {
    dev_ = disp.dispositivo();
    imagenes_ = disp.CrearBloque(kBytesImagenes, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image,
                                 "core test: images");
    codigo_ = disp.CrearBloque(kBytesCodigo,
                               DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code,
                               "core test: code");
    comandos_ = disp.CrearBloque(kBytesComandos, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached,
                                 "core test: commands");
    uniformes_ = disp.CrearBloque(kBytesUniformes, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached,
                                  "core test: uniforms");
    std::memset(dkMemBlockGetCpuAddr(uniformes_), 0, kBytesUniformes);
    datos_ = disp.CrearBloque(kBytesDatos, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached,
                              "core test: storage buffer");
    auto* d = static_cast<uint32_t*>(dkMemBlockGetCpuAddr(datos_));
    for (uint32_t i = 0; i < kBytesDatos / 4; ++i) {
      d[i] = i * 2654435761u;
    }
    DkCmdBufMaker cm;
    dkCmdBufMakerDefaults(&cm, dev_);
    cmd_ = dkCmdBufCreate(&cm);
  }

  void Liberar() {
    dkCmdBufDestroy(cmd_);
    for (DkMemBlock b : {uniformes_, datos_, comandos_, codigo_, imagenes_}) {
      disp_.DestruirBloque(b);
    }
  }

  bool Shader(DkShader& s, bool vertices, const std::string& glsl, const char* nombre) {
    const nfsmw::deko::Compilador::Resultado r = compilador_.Compilar(vertices, glsl);
    if (!r.ok) {
      REXLOG_ERROR("[core] shader {} does not compile: {}", nombre, r.log);
      return false;
    }
    struct Cabecera {
      uint32_t magia, bytes_cabecera, bytes_control, bytes_codigo, programas_offset, programas;
    } c;
    std::memcpy(&c, r.dksh.data(), sizeof(c));
    const uint32_t at = (codigo_usado_ + DK_SHADER_CODE_ALIGNMENT - 1) & ~uint32_t(DK_SHADER_CODE_ALIGNMENT - 1);
    if (at + c.bytes_codigo > kBytesCodigo - DK_SHADER_CODE_UNUSABLE_SIZE) {
      REXLOG_ERROR("[core] shader {}: no code memory left", nombre);
      return false;
    }
    std::memcpy(static_cast<uint8_t*>(dkMemBlockGetCpuAddr(codigo_)) + at, r.dksh.data() + c.bytes_control,
                c.bytes_codigo);
    controles_.push_back(r.dksh);  // deko3d keeps reading the control section
    DkShaderMaker m;
    dkShaderMakerDefaults(&m, codigo_, at);
    m.control = controles_.back().data();
    m.programId = 0;
    dkShaderInitialize(&s, &m);
    codigo_usado_ = at + c.bytes_codigo;
    uint32_t programa[6] = {};
    if (uint64_t(c.programas_offset) + sizeof(programa) <= r.dksh.size()) {
      std::memcpy(programa, r.dksh.data() + c.programas_offset, sizeof(programa));
    }
    REXLOG_INFO("[core] shader {}: {} bytes of code, {} registers, {} bytes of scratch per warp", nombre,
                c.bytes_codigo, programa[2], programa[5]);
    return dkShaderIsValid(&s);
  }

  // A 2D render target in the images block.
  bool Imagen(DkImage& imagen, DkImageFormat formato, uint32_t ancho, uint32_t alto) {
    DkImageLayoutMaker m;
    dkImageLayoutMakerDefaults(&m, dev_);
    m.type = DkImageType_2D;
    m.format = formato;
    m.flags = DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine;
    m.dimensions[0] = ancho;
    m.dimensions[1] = alto;
    DkImageLayout l;
    dkImageLayoutInitialize(&l, &m);
    const uint32_t alineacion = dkImageLayoutGetAlignment(&l);
    const uint32_t at = (imagenes_usado_ + alineacion - 1) / alineacion * alineacion;
    const uint64_t bytes = dkImageLayoutGetSize(&l);
    if (at + bytes > kBytesImagenes) {
      REXLOG_ERROR("[core] image {}x{} does not fit", ancho, alto);
      return false;
    }
    dkImageInitialize(&imagen, &l, imagenes_, at);
    imagenes_usado_ = uint32_t(at + bytes);
    return true;
  }

  DkCmdBuf Empezar() {
    dkCmdBufClear(cmd_);
    dkCmdBufAddMemory(cmd_, comandos_, 0, kBytesComandos);
    return cmd_;
  }

  // A full barrier after the rung's commands, the fence, the submit and a 2 s wait.
  bool Terminar(const char* nombre) {
    dkCmdBufBarrier(cmd_, DkBarrier_Full, 0);
    DkFence valla{};
    dkCmdBufSignalFence(cmd_, &valla, true);
    REXLOG_INFO("[core] {}: submitting", nombre);
    nfsmw::deko::VaciarRegistro();
    disp_.Enviar(dkCmdBufFinishList(cmd_), "the core test");
    const DkResult r = dkFenceWait(&valla, 2'000'000'000ll);
    if (r != DkResult_Success) {
      REXLOG_ERROR("[core] {}: did NOT finish in 2 s (result {}, queue in error: {})", nombre, int(r),
                   disp_.EnError() ? "yes" : "no");
      return false;
    }
    if (disp_.EnError()) {
      REXLOG_ERROR("[core] {}: finished, but the queue is in error (a GPU fault)", nombre);
      return false;
    }
    REXLOG_INFO("[core] {}: finished", nombre);
    return true;
  }

  // Targets, viewport, scissor and plain states, as a renderer pass would set them.
  void Pase(DkCmdBuf c, const DkImageView* color, const DkImageView* profundidad, uint32_t ancho, uint32_t alto) {
    dkCmdBufBindRenderTargets(c, color ? &color : nullptr, color ? 1 : 0, profundidad);
    const DkViewport vp = {0, 0, float(ancho), float(alto), 0.0f, 1.0f};
    const DkScissor tijera = {0, 0, ancho, alto};
    dkCmdBufSetViewports(c, 0, &vp, 1);
    dkCmdBufSetScissors(c, 0, &tijera, 1);
    DkRasterizerState rs;
    dkRasterizerStateDefaults(&rs);
    rs.cullMode = DkFace_None;
    DkColorState cs;
    dkColorStateDefaults(&cs);
    DkColorWriteState cws;
    dkColorWriteStateDefaults(&cws);
    DkDepthStencilState ds;
    dkDepthStencilStateDefaults(&ds);
    ds.depthTestEnable = profundidad != nullptr;
    ds.depthWriteEnable = profundidad != nullptr;
    ds.depthCompareOp = DkCompareOp_Lequal;
    dkCmdBufBindRasterizerState(c, &rs);
    dkCmdBufBindColorState(c, &cs);
    dkCmdBufBindColorWriteState(c, &cws);
    dkCmdBufBindDepthStencilState(c, &ds);
    dkCmdBufBindVtxAttribState(c, nullptr, 0);
    dkCmdBufBindVtxBufferState(c, nullptr, 0);
  }

  // The game's UBO bindings (VS 0 and 2, all zero: tessellation kind 0, vertex fetch format 0).
  void Uniformes(DkCmdBuf c) {
    const DkGpuAddr u = dkMemBlockGetGpuAddr(uniformes_);
    dkCmdBufBindUniformBuffer(c, DkStage_Vertex, 0, u, 4096);
    dkCmdBufBindUniformBuffer(c, DkStage_Vertex, 2, u + 4096, 4096);
  }

  // The storage buffer zeroed instead of filled with a pattern.
  void DatosACero() { std::memset(dkMemBlockGetCpuAddr(datos_), 0, kBytesDatos); }

  DkGpuAddr DireccionDatos() const { return dkMemBlockGetGpuAddr(datos_); }

  void Datos(DkCmdBuf c) {
    dkCmdBufBindStorageBuffer(c, DkStage_Vertex, 15, dkMemBlockGetGpuAddr(datos_), kBytesDatos);
  }

 private:
  nfsmw::deko::Dispositivo& disp_;
  nfsmw::deko::Compilador& compilador_;
  DkDevice dev_ = nullptr;
  DkMemBlock imagenes_ = nullptr, codigo_ = nullptr, comandos_ = nullptr, datos_ = nullptr, uniformes_ = nullptr;
  DkCmdBuf cmd_ = nullptr;
  uint32_t imagenes_usado_ = 0, codigo_usado_ = 0;
  std::vector<std::vector<uint8_t>> controles_;
};

}  // namespace

bool ProbarNucleo(nfsmw::deko::Dispositivo& disp, nfsmw::deko::Compilador& compilador,
                  const fh1::deko::PaqueteGlsl& paquete) {
  Banco b(disp, compilador);
  DkShader vs, vs_salidas, vs_dentro, vs_fuera, ps, ps_salidas, ps_vacio;
  const std::string datos(kVsDatos);
  auto con = [&](const char* d) {
    std::string s = datos;
    s.replace(s.find("DESPLAZAMIENTO"), 14, d);
    return s;
  };
  if (!b.Shader(vs, true, kVsSimple, "simple VS") || !b.Shader(vs_salidas, true, kVsSalidas, "26-output VS") ||
      !b.Shader(vs_dentro, true, con("1000u"), "storage buffer VS, in range") ||
      !b.Shader(vs_fuera, true, con("0x3FFFFFF0u"), "storage buffer VS, far out of range") ||
      !b.Shader(ps, false, kPsColor, "color PS") || !b.Shader(ps_salidas, false, kPsSalidas, "26-input PS") ||
      !b.Shader(ps_vacio, false, kPsVacio, "empty PS")) {
    REXLOG_ERROR("[core] the test shaders could not be made; test skipped");
    return true;
  }
  // The frame's first hung draw: FH1's shadow VS (variant 0 is the package's text as it is).
  constexpr uint64_t kVsSombra = 0x534DC79C6F722810ull;
  DkShader vs_sombra;
  bool hay_sombra = false;
  if (const fh1::deko::PaqueteGlsl::Entrada* e = paquete.Buscar(kVsSombra)) {
    const std::string glsl = paquete.Glsl(*e);
    hay_sombra = !glsl.empty() && b.Shader(vs_sombra, true, glsl, "FH1 shadow VS 534DC79C6F722810");
  }
  if (!hay_sombra) {
    REXLOG_ERROR("[core] FH1's shadow VS could not be made: its rungs are skipped");
  }
  DkImage color, profundidad, sombra;
  if (!b.Imagen(color, DkImageFormat_RGBA8_Unorm, 1280, 720) || !b.Imagen(profundidad, DkImageFormat_Z24S8, 1280, 720) ||
      !b.Imagen(sombra, DkImageFormat_Z24S8, 1040, 1040)) {
    return true;
  }
  DkImageView v_color, v_profundidad, v_sombra;
  dkImageViewDefaults(&v_color, &color);
  dkImageViewDefaults(&v_profundidad, &profundidad);
  dkImageViewDefaults(&v_sombra, &sombra);

  auto shaders = [](DkCmdBuf c, const DkShader& v, const DkShader& p) {
    const DkShader* par[2] = {&v, &p};
    dkCmdBufBindShaders(c, DkStageFlag_GraphicsMask, par, 2);
  };
  // As the renderer's InicioDeTrabajo: the fragment barrier with invalidations and the tiled cache off.
  auto inicio_renderer = [](DkCmdBuf c) {
    dkCmdBufBarrier(c, DkBarrier_Fragments,
                    DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors);
    dkCmdBufTiledCacheOp(c, DkTiledCacheOp_Disable);
  };

  struct Peldano {
    const char* nombre;
    std::function<void(DkCmdBuf)> grabar;
  };
  const Peldano peldanos[] = {
      {"1 a full barrier alone", [](DkCmdBuf) {}},
      {"2 a timestamp report", [&](DkCmdBuf c) { dkCmdBufReportCounter(c, DkCounter_Timestamp, b.DireccionDatos()); }},
      {"3 color clear 1280x720", [&](DkCmdBuf c) {
         b.Pase(c, &v_color, nullptr, 1280, 720);
         dkCmdBufClearColorFloat(c, 0, DkColorMask_RGBA, 0, 0, 1, 1);
       }},
      {"4 color and depth clear", [&](DkCmdBuf c) {
         b.Pase(c, &v_color, &v_profundidad, 1280, 720);
         dkCmdBufClearColorFloat(c, 0, DkColorMask_RGBA, 0, 0, 1, 1);
         dkCmdBufClearDepthStencil(c, true, 1.0f, 0xFF, 0);
       }},
      {"5 the renderer's work start (fragment barrier, tiled cache off)", inicio_renderer},
      {"6 one triangle", [&](DkCmdBuf c) {
         b.Pase(c, &v_color, &v_profundidad, 1280, 720);
         shaders(c, vs, ps);
         dkCmdBufDraw(c, DkPrimitive_Triangles, 3, 1, 0, 0);
       }},
      {"7 one triangle after the renderer's work start", [&](DkCmdBuf c) {
         inicio_renderer(c);
         b.Pase(c, &v_color, &v_profundidad, 1280, 720);
         shaders(c, vs, ps);
         dkCmdBufDraw(c, DkPrimitive_Triangles, 3, 1, 0, 0);
       }},
      {"8 quads (primitive 7)", [&](DkCmdBuf c) {
         b.Pase(c, &v_color, &v_profundidad, 1280, 720);
         shaders(c, vs, ps);
         dkCmdBufDraw(c, DkPrimitive_Quads, 4, 1, 0, 0);
       }},
      {"9 depth-only 1040x1040, empty PS, quads", [&](DkCmdBuf c) {
         b.Pase(c, nullptr, &v_sombra, 1040, 1040);
         dkCmdBufClearDepthStencil(c, true, 1.0f, 0xFF, 0);
         shaders(c, vs, ps_vacio);
         dkCmdBufDraw(c, DkPrimitive_Quads, 4, 1, 0, 0);
       }},
      {"10 26 varyings", [&](DkCmdBuf c) {
         b.Pase(c, &v_color, &v_profundidad, 1280, 720);
         shaders(c, vs_salidas, ps_salidas);
         dkCmdBufDraw(c, DkPrimitive_Triangles, 3, 1, 0, 0);
       }},
      {"11 VS reads a storage buffer at binding 15", [&](DkCmdBuf c) {
         b.Pase(c, &v_color, &v_profundidad, 1280, 720);
         b.Datos(c);
         shaders(c, vs_dentro, ps);
         dkCmdBufDraw(c, DkPrimitive_Triangles, 3, 1, 0, 0);
       }},
      {"12 VS reads a storage buffer far out of its range", [&](DkCmdBuf c) {
         b.Pase(c, &v_color, &v_profundidad, 1280, 720);
         b.Datos(c);
         shaders(c, vs_fuera, ps);
         dkCmdBufDraw(c, DkPrimitive_Triangles, 3, 1, 0, 0);
       }},
      {"13 FH1's shadow pass shape: work start, depth-only, storage buffer VS, quads, 16 draws", [&](DkCmdBuf c) {
         inicio_renderer(c);
         b.Pase(c, nullptr, &v_sombra, 1040, 1040);
         dkCmdBufClearDepthStencil(c, true, 1.0f, 0xFF, 0);
         b.Datos(c);
         shaders(c, vs_dentro, ps_vacio);
         for (int i = 0; i < 16; ++i) {
           dkCmdBufDraw(c, DkPrimitive_Quads, 4, 1, 0, 0);
         }
       }},
  };
  const Peldano peldanos_fh1[] = {
      {"14 FH1 shadow VS, zero uniforms, one triangle, color target", [&](DkCmdBuf c) {
         b.Pase(c, &v_color, &v_profundidad, 1280, 720);
         b.Uniformes(c);
         b.Datos(c);
         shaders(c, vs_sombra, ps);
         dkCmdBufDraw(c, DkPrimitive_Triangles, 3, 1, 0, 0);
       }},
      {"15 FH1 shadow VS, as the frame's draw 2: depth-only 1040x1040, empty PS, 112 quad vertices", [&](DkCmdBuf c) {
         b.Pase(c, nullptr, &v_sombra, 1040, 1040);
         b.Uniformes(c);
         b.Datos(c);
         shaders(c, vs_sombra, ps_vacio);
         dkCmdBufDraw(c, DkPrimitive_Quads, 112, 1, 0, 0);
       }},
      {"16 the same with the storage buffer zeroed", [&](DkCmdBuf c) {
         b.DatosACero();
         b.Pase(c, nullptr, &v_sombra, 1040, 1040);
         b.Uniformes(c);
         b.Datos(c);
         shaders(c, vs_sombra, ps_vacio);
         dkCmdBufDraw(c, DkPrimitive_Quads, 112, 1, 0, 0);
       }},
  };
  bool ok = true;
  for (const Peldano& p : peldanos) {
    p.grabar(b.Empezar());
    if (!b.Terminar(p.nombre)) {
      ok = false;
      break;
    }
  }
  for (const Peldano& p : peldanos_fh1) {
    if (!ok || !hay_sombra) {
      break;
    }
    p.grabar(b.Empezar());
    if (!b.Terminar(p.nombre)) {
      ok = false;
    }
  }
  if (ok) {
    REXLOG_INFO("[core] every rung finished: the core works; the hang comes from what FH1's draws bring");
    b.Liberar();
  }
  return ok;
}

}  // namespace fh1::replay
