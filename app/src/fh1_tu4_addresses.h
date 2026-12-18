// FH1-nx: Title Update 4 guest address & symbol mapping for FH1-nx host code (deko3d diagnostics and Forza Live).
//
// When PINYON_SHIFT_TITLE_UPDATE_V4 is 0/undefined (base retail disc 0.0.0.10), all addresses and sub_* symbols
// remain unchanged. When PINYON_SHIFT_TITLE_UPDATE_V4 is 1, verified TU4 mappings translate both sub_* / __imp__sub_*
// symbols and runtime guest addresses cleanly at compile time.
#pragma once

#include <cstdint>

#if defined(PINYON_SHIFT_TITLE_UPDATE_V4) && PINYON_SHIFT_TITLE_UPDATE_V4
#define FH1_IS_TITLE_UPDATE_V4 1
#else
#define FH1_IS_TITLE_UPDATE_V4 0
#endif

#if FH1_IS_TITLE_UPDATE_V4

// Verified TU4 function mappings used by FH1-nx Forza Live hooks (xam_loader_nx, lobby_buckets, world_drop_in,
// world_events, world_challenge).
#define sub_823ED888 sub_8241D948
#define __imp__sub_823ED888 __imp__sub_8241D948
#define sub_823FD208 sub_8242D1A0
#define __imp__sub_823FD208 __imp__sub_8242D1A0
#define sub_8247F018 sub_825A1EB8
#define __imp__sub_8247F018 __imp__sub_825A1EB8
#define sub_825548A0 sub_825D3860
#define __imp__sub_825548A0 __imp__sub_825D3860
#define sub_82568BD8 sub_825DEDD8
#define __imp__sub_82568BD8 __imp__sub_825DEDD8
#define sub_82573660 sub_825E8608
#define __imp__sub_82573660 __imp__sub_825E8608
#define sub_82577AD8 sub_825EC700
#define __imp__sub_82577AD8 __imp__sub_825EC700
#define sub_825ADB30 sub_82633570
#define __imp__sub_825ADB30 __imp__sub_82633570
#define sub_825F5AA8 sub_82699E48
#define __imp__sub_825F5AA8 __imp__sub_82699E48
#define sub_82865340 sub_82915B58
#define __imp__sub_82865340 __imp__sub_82915B58
#define sub_828653D8 sub_82915BE0
#define __imp__sub_828653D8 __imp__sub_82915BE0
#define sub_828655E0 sub_82915DF0
#define __imp__sub_828655E0 __imp__sub_82915DF0
#define sub_8286A468 sub_8291AEA0
#define __imp__sub_8286A468 __imp__sub_8291AEA0
#define sub_8286A800 sub_8291B238
#define __imp__sub_8286A800 __imp__sub_8291B238
#define sub_8286FC98 sub_82920608
#define __imp__sub_8286FC98 __imp__sub_82920608
#define sub_828736E0 sub_824B06A0
#define __imp__sub_828736E0 __imp__sub_824B06A0
#define sub_828754A0 sub_82926648
#define __imp__sub_828754A0 __imp__sub_82926648
#define sub_82875840 sub_829269E8
#define __imp__sub_82875840 __imp__sub_829269E8
#define sub_82875FB8 sub_82927160
#define __imp__sub_82875FB8 __imp__sub_82927160
#define sub_82876378 sub_82927530
#define __imp__sub_82876378 __imp__sub_82927530
#define sub_82877470 sub_82928648
#define __imp__sub_82877470 __imp__sub_82928648
#define sub_8287BBE0 sub_8292CFF8
#define __imp__sub_8287BBE0 __imp__sub_8292CFF8
#define sub_8287F670 sub_82930AF8
#define __imp__sub_8287F670 __imp__sub_82930AF8
#define sub_82880A88 sub_82931F10
#define __imp__sub_82880A88 __imp__sub_82931F10
#define sub_8289B618 sub_8294CF88
#define __imp__sub_8289B618 __imp__sub_8294CF88
#define sub_8299FB40 sub_82A54068
#define __imp__sub_8299FB40 __imp__sub_82A54068
#define sub_82CDC5A0 sub_82D9E548
#define __imp__sub_82CDC5A0 __imp__sub_82D9E548

#endif  // FH1_IS_TITLE_UPDATE_V4

namespace fh1nx {

// Translates a base-disc guest code or data address to Title Update 4 when built with PINYON_SHIFT_TITLE_UPDATE_V4=1.
constexpr uint32_t Fh1GuestAddr(uint32_t base_addr) {
#if FH1_IS_TITLE_UPDATE_V4
  switch (base_addr) {
    case 0x82624B04u: return 0x826CC2B4u;
    case 0x82633824u: return 0x826DBBFCu;
    case 0x826E5354u: return 0x827938ACu;
    case 0x8270101Cu: return 0x827B1FDCu;
    case 0x828196F4u: return 0x828C0CD4u;
    case 0x8281B364u: return 0x828C4124u;
    case 0x82865528u: return 0x82915D38u;
    case 0x8286A418u: return 0x8291AE40u;
    case 0x82875A10u: return 0x82926BB8u;
    case 0x8288DCD8u: return 0x8293EEB0u;
    case 0x82893B20u: return 0x82944EF8u;
    case 0x829980E8u: return 0x82A4C660u;
    case 0x832DF00Cu: return 0x833CAACCu;
    case 0x832DF024u: return 0x833CAAE4u;
    case 0x832DF034u: return 0x833CAAF4u;  // process heap handle (+0x10 after game holder 0x832DF024)
    case 0x832FF054u: return 0x833EDC08u;
    case 0x832FF090u: return 0x833EDC44u;
    case 0x83305CC4u: return 0x833F4A80u;
    default: return 0u;
  }
#else
  return base_addr;
#endif
}

}  // namespace fh1nx
