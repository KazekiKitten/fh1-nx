# Notice

FH1-nx — a native Nintendo Switch port of Forza Horizon, built from the player's own copy of the game.

Copyright (C) 2026 KazekiKitten and the FH1-nx contributors.

FH1-nx is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation, version 3 (see [LICENSE](LICENSE)), with the additional terms below. It is
distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

Parts that come from other projects keep their own licenses and notices: Pinyon Shift's code in `app/pinyon/`
(BSD 3-Clause), the vendored code in `thirdparty/` (XenosRecomp: MIT; uam: fincs's license, its `mesa-imported/`
folder: Mesa's), and the code derived from nfsmw-nx (GPL-3.0). See the credits in [README.md](README.md).

## Additional terms (GNU GPL version 3, section 7)

These terms apply to the material the FH1-nx authors added to the work (everything not marked as coming from another
project), as section 7 of the GPL allows:

1. **Notices (section 7(b)).** You must keep this file, the copyright notices and the author attributions of FH1-nx
   (this file, [README.md](README.md)'s credits and the notices in the source files) in every copy and every modified
   version you convey, in source and in object form. A program shown to users (an NRO, an NSP, a forwarder, a
   package of any kind) must keep, where its documentation, release notes or download page can show it, the line
   "Based on FH1-nx (https://github.com/KazekiKitten/fh1-nx), licensed under the GNU GPL v3".
2. **Origin (section 7(c)).** You must not misrepresent the origin of FH1-nx: a modified version must be marked as
   modified, in a way a user can see, and must not be presented as an official FH1-nx release. Official releases are
   only the ones published at https://github.com/KazekiKitten/fh1-nx/releases and through
   https://kazekikitten.github.io/fh1-nx-installer/.
3. **Names (section 7(e)).** This license does not grant any right to use the name "FH1-nx", its logo or the names of
   its authors to name, brand, advertise or endorse any product, package or distribution. See
   [TRADEMARK.md](TRADEMARK.md).

## What FH1-nx never contains

FH1-nx does not contain, and its authors do not distribute, any of the game's files. Forza Horizon is a trademark of
Microsoft; this project isn't affiliated with Microsoft, Playground Games, Turn 10, Firelight Technologies or Nintendo.
A package that bundles FH1-nx with the game's files (for example an NSP with `game_root` inside) is not made, endorsed
or supported by the FH1-nx authors: distributing the game's files infringes Microsoft's copyright, and such a package
usually also breaks this license (see [docs/takedowns.md](docs/takedowns.md)).

## SMAA

`thirdparty/smaa/` holds SMAA (Subpixel Morphological Antialiasing: Jimenez, Echevarria, Masia, Navarro and Gutierrez), MIT
licence (`thirdparty/smaa/LICENSE.txt`), taken from renut_nx_ultimate_base. The renderer compiles its `SMAA.hlsl` as GLSL
(`src/renderer/fh1_dk_smaa.cpp`, `fh1_dk_smaa_fuente.inc`) and uses its two lookup textures (`AreaTex.h`, `SearchTex.h`).

## CTB client library

`thirdparty/ctb-client/` holds mctrig, the client library of Controller ToolBox (CTB) 0.6.23, copyright (C) 2026 the
Controller ToolBox (CTB) contributors, GPL-2.0-or-later (`thirdparty/ctb-client/LICENSE`), used here under GPL-3.0 as
"or later" allows. FH1-nx reads the analog triggers with it (`app/src/fh1_ctb_triggers.cpp`).
