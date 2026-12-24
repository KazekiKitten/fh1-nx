// FH1-nx: starts the Title Update 4 program packed in this NRO's RomFS (docs/single-nro-tu4.md). Base game program on
// the Switch 1 only.
//
// libnx calls userAppInit with the SD card mounted and before the C++ constructors: the game's own start has not begun,
// so the program leaves as an empty homebrew does and the loader opens the other one. Any failure returns, and the base
// game starts as always.

#include "fh1_tu4_launcher.h"

#include <cstdio>
#include <string>

#include <switch.h>

#include "fh1_tu4_launch_core.h"

// Not in libnx's headers.
extern "C" {
extern int __system_argc;
extern char** __system_argv;
void NX_NORETURN __libnx_exit(int rc);
}

namespace {

char g_note[512];

}  // namespace

namespace fh1nx::tu4 {

const char* LauncherNote() { return g_note; }

}  // namespace fh1nx::tu4

// "used": only libnx refers to it, with a weak reference that LTO does not see.
extern "C" __attribute__((used)) void userAppInit(void) {
  using namespace fh1nx::tu4;
  const std::string self = __system_argc > 0 ? __system_argv[0] : "";
  if (self.compare(0, 6, "sdmc:/") != 0) {
    std::snprintf(g_note, sizeof(g_note), "base game: not started from the SD card (%s)", self.c_str());
    return;
  }
  const std::string arguments = JoinArguments(__system_argc, __system_argv, 2048);
  Request request;
  request.nro_folder = self.substr(0, self.rfind('/'));
  request.payload_folder = "romfs:/tu4";
  request.can_chain = envHasNextLoad() && !arguments.empty();
  request.open_payload = [] { return R_SUCCEEDED(romfsInit()); };
  std::string note;
  const std::string program = Choose(request, note);
  romfsExit();
  std::snprintf(g_note, sizeof(g_note), "%s", note.c_str());
  if (program.empty()) return;
  if (program.size() >= 512 || R_FAILED(envSetNextLoad(program.c_str(), arguments.c_str()))) {
    std::snprintf(g_note, sizeof(g_note), "base game: the homebrew loader refused %s", program.c_str());
    return;
  }
  __libnx_exit(0);
}
