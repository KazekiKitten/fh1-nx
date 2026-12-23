// Shared bench helper hooks (log capture, fake heap, stubs).
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace fh1::bench {

// Configure the executable folder returned by rex::filesystem::GetExecutableFolder()
// (where RenderDk looks for deko3d_glsl.bin and fh1_shaders.nfsspv).
void SetShaderDir(const std::filesystem::path& dir);

// Capture REXLOG lines into an optional buffer for inspecting DL-2.1 / RenderDk reports.
void SetLogCapture(bool enable);
void SetLogVerbose(bool verbose);
std::vector<std::string> TakeCapturedLogs();

}  // namespace fh1::bench
