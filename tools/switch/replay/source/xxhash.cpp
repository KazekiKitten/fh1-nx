// FH1-nx replay NRO: xxHash's functions for the renderer files that include xxhash.h without XXH_INLINE_ALL, with
// memcpy reads (XXH_FORCE_MEMORY_ACCESS 0), as nfsmw_shader_library.cpp explains.
#define XXH_FORCE_MEMORY_ACCESS 0
#define XXH_STATIC_LINKING_ONLY
#define XXH_IMPLEMENTATION
#include <xxhash.h>
