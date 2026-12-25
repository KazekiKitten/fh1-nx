// FH1-nx: On-console immersive camera archive builder and overlay mounter.
// Off by default (fh1_immersive_camera = false); when off nothing is mounted, read or written.
#pragma once

#include <filesystem>

namespace rex {
class Runtime;
}  // namespace rex

namespace fh1nx::camara {

// Called from OnPostSetup right after fh1nx::dlc::InitializeRuntime.
void InitializeRuntime(rex::Runtime* runtime, const std::filesystem::path& app_folder,
                       const std::filesystem::path& game_data_root);

}  // namespace fh1nx::camara
