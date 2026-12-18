// FH1-nx: XamEnumerate with console-exact asynchronous completion codes.

#include "guest_memory_nx.h"

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xenumerator.h>
#include <rex/system/xtypes.h>

#include <cstdint>

using forza::GuestPtr;

// DWORD XamEnumerate(HANDLE enumerator, DWORD flags, void* buffer, DWORD buffer_size,
//                    DWORD* items_returned, XOVERLAPPED* overlapped)
extern "C" REX_FUNC(__imp__XamEnumerate) {
  const uint32_t handle = ctx.r3.u32;
  const uint32_t buffer = ctx.r5.u32;
  const uint32_t overlapped = ctx.r8.u32;
  if (!overlapped) {
    static forza::GuestFunc sdk = FORZA_SDK_ORIG(XamEnumerate);
    if (sdk) sdk(ctx, base);
    return;
  }

  using namespace rex;
  using namespace rex::system;
  auto enumerator = REX_KERNEL_OBJECTS()->LookupObject<XEnumerator>(handle);
  if (!enumerator) {
    ctx.r3.u64 = X_ERROR_INVALID_HANDLE;
    return;
  }
  auto run = [enumerator, buffer, base](uint32_t& extended_error, uint32_t& length) -> X_RESULT {
    uint32_t item_count = 0;
    X_RESULT result = buffer ? enumerator->WriteItems(buffer, GuestPtr(base, buffer), &item_count)
                             : X_RESULT(X_ERROR_INVALID_PARAMETER);
    extended_error = X_HRESULT_FROM_WIN32(result);
    length = item_count;
    return result ? X_RESULT(X_ERROR_FUNCTION_FAILED) : X_RESULT(X_ERROR_SUCCESS);
  };
  REX_KERNEL_STATE()->CompleteOverlappedDeferredEx(run, overlapped);
  ctx.r3.u64 = X_ERROR_IO_PENDING;
}
