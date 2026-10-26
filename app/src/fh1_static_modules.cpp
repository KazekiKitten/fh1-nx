// Nintendo Switch: FH1's two recompiled guest modules (speechfacade_default.xex and xmediafacade_default.xex, the
// facades the title loads with XexLoadImage) are linked into the NRO instead of being shared libraries the runtime
// opens (an NRO cannot load libraries). CMakeLists.txt partially links each module's archive into one object, makes
// everything but its two entry points local (all three trees are generated with the project name pinyon_shift, so
// their other globals would collide) and renames those two; they are registered here under the shared library names
// of generated/default/module_registry.cpp, which KernelState::LoadUserModule looks up first. (sa2-nx's scheme.)

#include <rex/system/static_modules.h>

extern "C" void ReXModule_Register_SpeechFacade(rex::runtime::IModuleRegistrar* registrar);
extern "C" const rex::PPCImageInfo* ReXModule_GetImageInfo_SpeechFacade();
extern "C" void ReXModule_Register_XMediaFacade(rex::runtime::IModuleRegistrar* registrar);
extern "C" const rex::PPCImageInfo* ReXModule_GetImageInfo_XMediaFacade();

namespace {

const bool g_registered = [] {
  rex::system::RegisterStaticModule("pinyon_shift_SpeechFacade_default", ReXModule_Register_SpeechFacade,
                                    ReXModule_GetImageInfo_SpeechFacade);
  rex::system::RegisterStaticModule("pinyon_shift_XMediaFacade_default", ReXModule_Register_XMediaFacade,
                                    ReXModule_GetImageInfo_XMediaFacade);
  return true;
}();

}  // namespace
