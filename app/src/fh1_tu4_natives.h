// FH1-nx: what the hand-written natives need to serve Title Update 4 as well: its names for the guest functions they
// replace or call, and its values for the addresses in their code. For the base game this header changes nothing.
//
// Only functions whose code is the same in both versions (tools/switch/tu4_map.py: "exact") are listed; a native of a
// changed function stays inside #if !FH1_IS_TITLE_UPDATE_V4. Macros only, and included before the first sub_ name.
#pragma once

#if defined(PINYON_SHIFT_TITLE_UPDATE_V4) && PINYON_SHIFT_TITLE_UPDATE_V4

#include "fh1_tu4_addresses.h"  // also the names both headers need: sub_823FD208, sub_8247F018

// FH1_ADDR(0x8227EBB0u): the base game's literal, or its Title Update 4 value below. A missing one does not compile.
#define FH1_ADDR(a) FH1_TU4_##a

// The image: size, start of the code, size of the code (REX_IMAGE_SIZE, REX_CODE_BASE, REX_CODE_SIZE).
#define FH1_TU4_0x1620000ull 0x1730000ull
#define FH1_TU4_0x823E0000ull 0x82410000ull
#define FH1_TU4_0xE0F59Cull 0xEAA19Cull

// Data and function addresses.
#define FH1_TU4_0x82239998u 0x8224CAF8u
#define FH1_TU4_0x8223A6E0u 0x82002760u
#define FH1_TU4_0x8227EBB0 0x82291DD0
#define FH1_TU4_0x8227EBB0u 0x82291DD0u
#define FH1_TU4_0x8227EBC0 0x82291DE0
#define FH1_TU4_0x8227EBC0u 0x82291DE0u
#define FH1_TU4_0x8227EBD0 0x82291DF0
#define FH1_TU4_0x8227EBD0u 0x82291DF0u
#define FH1_TU4_0x82C09C08u 0x82CC9458u
#define FH1_TU4_0x82E08BB0u 0x82ECACE8u
#define FH1_TU4_0x82FB76C0u 0x83078858u
#define FH1_TU4_0x832AF770u 0x8339B190u
#define FH1_TU4_0x832B9B84u 0x833A5674u
#define FH1_TU4_0x832B9B88u 0x833A5678u
#define FH1_TU4_0x832B9CC4u 0x833A57B4u
#define FH1_TU4_0x832B9CC5u 0x833A57B5u
#define FH1_TU4_0x832C1008 0x833ACAF8
#define FH1_TU4_0x832E2960u 0x833D02A0u
#define FH1_TU4_0x832FF054 0x833EDC08
#define FH1_TU4_0x833067E0 0x833F5600
#define FH1_TU4_0x834A9930u 0x8359F1A0u
#define FH1_TU4_0x834ACA60u 0x835A2450u
#define FH1_TU4_0x834AD420u 0x835A2E10u
#define FH1_TU4_0x834B36A8u 0x835A90B8u
#define FH1_TU4_0x834BE690u 0x835B40E8u
#define FH1_TU4_0x834BE720u 0x835B4178u
#define FH1_TU4_0x834DFAC8u 0x835D5518u

// Return addresses (the caller's place, for ctx.lr).
#define FH1_TU4_0x82413268u 0x82443218u
#define FH1_TU4_0x82415DCC 0x82445D7C
#define FH1_TU4_0x82415E04 0x82445DB4
#define FH1_TU4_0x82415F14 0x82445EC4
#define FH1_TU4_0x82416934 0x824468E4
#define FH1_TU4_0x8245032C 0x8247F9E4
#define FH1_TU4_0x824E3B78 0x82552068
#define FH1_TU4_0x824E3B80 0x82552070
#define FH1_TU4_0x824E3F5C 0x8255244C
#define FH1_TU4_0x825265E8u 0x82590D08u
#define FH1_TU4_0x82D04C60u 0x82DC67B0u
#define FH1_TU4_0x82D04C80u 0x82DC67D0u
#define FH1_TU4_0x82D147F4u 0x82DD6624u
#define FH1_TU4_0x82D1481Cu 0x82DD664Cu
#define FH1_TU4_0x82D14E24 0x82DD6C54
#define FH1_TU4_0x82D65648 0x82E27AE8
#define FH1_TU4_0x82D65698 0x82E27B38
#define FH1_TU4_0x82D65874 0x82E27D14
#define FH1_TU4_0x82D65894 0x82E27D34
#define FH1_TU4_0x82D658F8 0x82E27D98
#define FH1_TU4_0x82D65924 0x82E27DC4
#define FH1_TU4_0x82E47F20 0x82F09A38
#define FH1_TU4_0x82E47F28 0x82F09A40
#define FH1_TU4_0x82E49C30u 0x82F0B6B8u
#define FH1_TU4_0x82E49ED8u 0x82F0B960u
#define FH1_TU4_0x82E49EE0u 0x82F0B968u
#define FH1_TU4_0x82E4CEFCu 0x82F0E9ACu
#define FH1_TU4_0x82E4CFAC 0x82F0EA5C
#define FH1_TU4_0x82E4CFB8 0x82F0EA68
#define FH1_TU4_0x82E4CFE8 0x82F0EA98
#define FH1_TU4_0x82E4D000 0x82F0EAB0
#define FH1_TU4_0x82E4D018 0x82F0EAC8
#define FH1_TU4_0x82E4D038 0x82F0EAE8
#define FH1_TU4_0x82E4D054 0x82F0EB04
#define FH1_TU4_0x82E4D05C 0x82F0EB0C
#define FH1_TU4_0x82E4D070 0x82F0EB20
#define FH1_TU4_0x82E4D088 0x82F0EB38
#define FH1_TU4_0x82E4D090 0x82F0EB40
#define FH1_TU4_0x82E4D098 0x82F0EB48
#define FH1_TU4_0x82E4D0A0 0x82F0EB50
#define FH1_TU4_0x82FAE140 0x8306F370
#define FH1_TU4_0x82FB7804 0x8307899C
#define FH1_TU4_0x82FB78A8 0x83078A40
#define FH1_TU4_0x82FB7918 0x83078AB0
#define FH1_TU4_0x82FB7930 0x83078AC8
#define FH1_TU4_0x82FB7958 0x83078AF0
#define FH1_TU4_0x82FB7974 0x83078B0C
#define FH1_TU4_0x82FB7AE4 0x83078C7C
#define FH1_TU4_0x82FB7B80 0x83078D18
#define FH1_TU4_0x8300D7F0 0x830CE930

// Functions.
#define sub_823E91C0 sub_82419270
#define __imp__sub_823E91C0 __imp__sub_82419270
#define sub_823F3138 sub_82423128
#define __imp__sub_823F3138 __imp__sub_82423128
#define sub_823F3DF0 sub_82423E40
#define __imp__sub_823F3DF0 __imp__sub_82423E40
#define sub_823F4FE8 sub_82425038
#define __imp__sub_823F4FE8 __imp__sub_82425038
#define sub_8240CF68 sub_8243CF18
#define __imp__sub_8240CF68 __imp__sub_8243CF18
#define sub_82413240 sub_824431F0
#define __imp__sub_82413240 __imp__sub_824431F0
#define sub_82415D50 sub_82445D00
#define __imp__sub_82415D50 __imp__sub_82445D00
#define sub_82415EA8 sub_82445E58
#define __imp__sub_82415EA8 __imp__sub_82445E58
#define sub_824168B0 sub_82446860
#define __imp__sub_824168B0 __imp__sub_82446860
#define sub_82435E78 sub_82465E28
#define __imp__sub_82435E78 __imp__sub_82465E28
#define sub_8243EB10 sub_8246EC18
#define __imp__sub_8243EB10 __imp__sub_8246EC18
#define sub_8243FA20 sub_8246FB28
#define __imp__sub_8243FA20 __imp__sub_8246FB28
#define sub_8243FF70 sub_82470078
#define __imp__sub_8243FF70 __imp__sub_82470078
#define sub_82440CF8 sub_82470E00
#define __imp__sub_82440CF8 __imp__sub_82470E00
#define sub_82441048 sub_82471150
#define __imp__sub_82441048 __imp__sub_82471150
#define sub_824415F0 sub_824716F8
#define __imp__sub_824415F0 __imp__sub_824716F8
#define sub_824416C8 sub_824717D0
#define __imp__sub_824416C8 __imp__sub_824717D0
#define sub_82442528 sub_82472748
#define __imp__sub_82442528 __imp__sub_82472748
#define sub_82450160 sub_8247F818
#define __imp__sub_82450160 __imp__sub_8247F818
#define sub_8245BFE0 sub_8248B6C8
#define __imp__sub_8245BFE0 __imp__sub_8248B6C8
#define sub_8245E938 sub_8248E190
#define __imp__sub_8245E938 __imp__sub_8248E190
#define sub_82462098 sub_82491930
#define __imp__sub_82462098 __imp__sub_82491930
#define sub_824679E8 sub_82497230
#define __imp__sub_824679E8 __imp__sub_82497230
#define sub_8246A598 sub_82499E20
#define __imp__sub_8246A598 __imp__sub_82499E20
#define sub_824A5C78 sub_82665FF0
#define __imp__sub_824A5C78 __imp__sub_82665FF0
#define sub_824AFB20 sub_82E55D58
#define __imp__sub_824AFB20 __imp__sub_82E55D58
#define sub_824E3B38 sub_82552028
#define __imp__sub_824E3B38 __imp__sub_82552028
#define sub_82526248 sub_82590840
#define __imp__sub_82526248 __imp__sub_82590840
#define sub_825265B0 sub_82590CD0
#define __imp__sub_825265B0 __imp__sub_82590CD0
#define sub_82544510 sub_82D67490
#define __imp__sub_82544510 __imp__sub_82D67490
#define sub_828CE228 sub_8297FF70
#define __imp__sub_828CE228 __imp__sub_8297FF70
#define sub_828D8AB0 sub_8298A7D0
#define __imp__sub_828D8AB0 __imp__sub_8298A7D0
#define sub_82A7B3C4 sub_82B38474
#define __imp__sub_82A7B3C4 __imp__sub_82B38474
#define sub_82A7DBB8 sub_82B3AC68
#define __imp__sub_82A7DBB8 __imp__sub_82B3AC68
#define sub_82C00E50 sub_82CC02E8
#define __imp__sub_82C00E50 __imp__sub_82CC02E8
#define sub_82C014C0 sub_82CC0940
#define __imp__sub_82C014C0 __imp__sub_82CC0940
#define sub_82C01530 sub_82CC09B0
#define __imp__sub_82C01530 __imp__sub_82CC09B0
#define sub_82CFD280 sub_82DBEFF8
#define __imp__sub_82CFD280 __imp__sub_82DBEFF8
#define sub_82CFDB38 sub_82DBF8B0
#define __imp__sub_82CFDB38 __imp__sub_82DBF8B0
#define sub_82D004E0 sub_82DC2330
#define __imp__sub_82D004E0 __imp__sub_82DC2330
#define sub_82D03AB0 sub_82DC5600
#define __imp__sub_82D03AB0 __imp__sub_82DC5600
#define sub_82D04C00 sub_82DC6750
#define __imp__sub_82D04C00 __imp__sub_82DC6750
#define sub_82D123D0 sub_82DD4248
#define __imp__sub_82D123D0 __imp__sub_82DD4248
#define sub_82D132B0 sub_82DD5128
#define __imp__sub_82D132B0 __imp__sub_82DD5128
#define sub_82D145B8 sub_82DD63E8
#define __imp__sub_82D145B8 __imp__sub_82DD63E8
#define sub_82D14DD8 sub_82DD6C08
#define __imp__sub_82D14DD8 __imp__sub_82DD6C08
#define sub_82D5C9D0 sub_82E1EEB0
#define __imp__sub_82D5C9D0 __imp__sub_82E1EEB0
#define sub_82D65608 sub_82E27AA8
#define __imp__sub_82D65608 __imp__sub_82E27AA8
#define sub_82D8E600 sub_82E506D0
#define __imp__sub_82D8E600 __imp__sub_82E506D0
#define sub_82DE7330 sub_824CEAB0
#define __imp__sub_82DE7330 __imp__sub_824CEAB0
#define sub_82E47EA0 sub_82F099B8
#define __imp__sub_82E47EA0 __imp__sub_82F099B8
#define sub_82E48580 sub_82F09FB0
#define __imp__sub_82E48580 __imp__sub_82F09FB0
#define sub_82E49C08 sub_82F0B690
#define __imp__sub_82E49C08 __imp__sub_82F0B690
#define sub_82E4A4E0 sub_82F0BF68
#define __imp__sub_82E4A4E0 __imp__sub_82F0BF68
#define sub_82E4CB78 sub_82F0E628
#define __imp__sub_82E4CB78 __imp__sub_82F0E628
#define sub_82E4CEE0 sub_82F0E990
#define __imp__sub_82E4CEE0 __imp__sub_82F0E990
#define sub_82E4CF90 sub_82F0EA40
#define __imp__sub_82E4CF90 __imp__sub_82F0EA40
#define sub_82F23088 sub_82FE4038
#define __imp__sub_82F23088 __imp__sub_82FE4038
#define sub_82F231E0 sub_82FE4190
#define __imp__sub_82F231E0 __imp__sub_82FE4190
#define sub_82F24848 sub_82FE5938
#define __imp__sub_82F24848 __imp__sub_82FE5938
#define sub_82F2DDC8 sub_82FEF130
#define __imp__sub_82F2DDC8 __imp__sub_82FEF130
#define sub_82F2FE00 sub_82FF0EE8
#define __imp__sub_82F2FE00 __imp__sub_82FF0EE8
#define sub_82F496F8 sub_8300A788
#define __imp__sub_82F496F8 __imp__sub_8300A788
#define sub_82F90A00 sub_83051B00
#define __imp__sub_82F90A00 __imp__sub_83051B00
#define sub_82FAB640 sub_8306C870
#define __imp__sub_82FAB640 __imp__sub_8306C870
#define sub_82FAB740 sub_8306C970
#define __imp__sub_82FAB740 __imp__sub_8306C970
#define sub_82FAC780 sub_8306D9B0
#define __imp__sub_82FAC780 __imp__sub_8306D9B0
#define sub_82FAC8A8 sub_8306DAD8
#define __imp__sub_82FAC8A8 __imp__sub_8306DAD8
#define sub_82FAE0B8 sub_8306F2E8
#define __imp__sub_82FAE0B8 __imp__sub_8306F2E8
#define sub_82FB76C0 sub_83078858
#define __imp__sub_82FB76C0 __imp__sub_83078858
#define sub_82FCD580 sub_8308E678
#define __imp__sub_82FCD580 __imp__sub_8308E678
#define sub_83000278 sub_830C1400
#define __imp__sub_83000278 __imp__sub_830C1400
#define sub_83000350 sub_830C14D8
#define __imp__sub_83000350 __imp__sub_830C14D8
#define sub_8300C100 sub_830CD240
#define __imp__sub_8300C100 __imp__sub_830CD240
#define sub_823F0E78 sub_82420E30
#define __imp__sub_823FEC10 __imp__sub_8242EBA8
#define sub_8300D580 sub_830CE6C0
#define __imp__sub_8300D580 __imp__sub_830CE6C0
#define sub_8301CC08 sub_830DDDA0
#define __imp__sub_8301CC08 __imp__sub_830DDDA0
#define sub_8302A1B8 sub_830EB368
#define __imp__sub_8302A1B8 __imp__sub_830EB368
#define sub_83133430 sub_831F44C8
#define __imp__sub_83133430 __imp__sub_831F44C8
#define sub_831335F0 sub_831F4688
#define __imp__sub_831335F0 __imp__sub_831F4688

#else

#define FH1_ADDR(a) a
#ifndef FH1_IS_TITLE_UPDATE_V4
#define FH1_IS_TITLE_UPDATE_V4 0
#endif

#endif
