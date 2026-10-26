// FH1-nx installer page: DXC compiled to WebAssembly (link_dxc_wasm.sh), one entry point for the page's JavaScript.
//
// The compile XenosRecomp makes for the deko3d SPIR-V (BANJO_DEKO3D_SPIRV_DIR, dxc_compiler.cpp with deko3d = true),
// with the same source buffer and the same arguments, so the SPIR-V is byte for byte the PC build's. DXC is
// microsoft/DirectXShaderCompiler at 0d3ee6b5, the commit of the Linux release the PC build uses (1.9.2607).
//
//   compile(input path, output path, pixel) -> 0 and the SPIR-V at the output path; diagnostics go to stderr
#include <emscripten/emscripten.h>

#include <cstdio>
#include <string>

#include "dxc/Support/WinIncludes.h"
#include "dxc/dxcapi.h"

namespace {

IDxcCompiler3* g_compiler = nullptr;

bool ReadFile(const char* path, std::string& data) {
  FILE* f = std::fopen(path, "rb");
  if (!f) {
    return false;
  }
  std::fseek(f, 0, SEEK_END);
  const long size = std::ftell(f);
  std::fseek(f, 0, SEEK_SET);
  data.resize(size > 0 ? size_t(size) : 0);
  const size_t got = data.empty() ? 0 : std::fread(data.data(), 1, data.size(), f);
  std::fclose(f);
  return got == data.size();
}

}  // namespace

extern "C" EMSCRIPTEN_KEEPALIVE int compile(const char* input, const char* output, int pixel) {
  if (!g_compiler && FAILED(DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&g_compiler)))) {
    std::fprintf(stderr, "dxc_web: could not create the compiler\n");
    return 1;
  }
  std::string source;
  if (!ReadFile(input, source)) {
    std::fprintf(stderr, "dxc_web: cannot read %s\n", input);
    return 2;
  }
  // XenosRecomp: the text with its size, no encoding, no include handler; the target and -HV as one argument each.
  DxcBuffer buffer{};
  buffer.Ptr = source.c_str();
  buffer.Size = source.size();
  const wchar_t* args[] = {pixel ? L"-T ps_6_0" : L"-T vs_6_0", L"-HV 2021", L"-all-resources-bound", L"-spirv",
                           L"-fvk-use-dx-layout", L"-DBANJO_DEKO3D", L"-Qstrip_debug", L"-DRENUT_RECOMP"};
  IDxcResult* result = nullptr;
  if (FAILED(g_compiler->Compile(&buffer, args, sizeof(args) / sizeof(args[0]), nullptr, IID_PPV_ARGS(&result))) ||
      !result) {
    std::fprintf(stderr, "dxc_web: Compile() failed for %s\n", input);
    return 3;
  }
  HRESULT status = S_OK;
  result->GetStatus(&status);
  int rc = 0;
  if (FAILED(status)) {
    IDxcBlobUtf8* errors = nullptr;
    if (result->HasOutput(DXC_OUT_ERRORS) &&
        SUCCEEDED(result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errors), nullptr)) && errors) {
      std::fputs(errors->GetStringPointer(), stderr);
      errors->Release();
    }
    rc = 4;
  } else {
    IDxcBlob* spirv = nullptr;
    if (FAILED(result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&spirv), nullptr)) || !spirv) {
      rc = 5;
    } else {
      FILE* f = std::fopen(output, "wb");
      rc = f && std::fwrite(spirv->GetBufferPointer(), 1, spirv->GetBufferSize(), f) == spirv->GetBufferSize() ? 0 : 6;
      if (f) {
        std::fclose(f);
      }
      spirv->Release();
    }
  }
  result->Release();
  return rc;
}
