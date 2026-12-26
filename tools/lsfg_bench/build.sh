#!/bin/bash
# lsfgbench.nro: frame generation of this tree against an older commit's, both the renderer's own file, on six frames of a
# recording. GPU ms a real frame into sdmc:/switch/lsfgbench.txt; needs the player's shader cache on the card.
#   usage: VIDEO=<1280x720 recording> [AT=<second>] [DEKO=-ldeko3dd: deko3d's checks] build.sh [commit]
set -e
cd "$(dirname "$0")"; R=../..; UAM=${UAM:-$R/out/host/uam/uam}; C=${1:-a78fecb}
rm -rf build; mkdir -p build/copia romfs; rm -f romfs/*
ffmpeg -v error -y -ss "${AT:-3}" -i "${VIDEO:?a 1280x720 recording of the game}" -frames:v 6 -pix_fmt rgba -f rawvideo romfs/frames.rgba
# The older file under another name, with this tree's timestamps around its chain and its two copies.
git show "$C:src/renderer/fh1_dk_lsfg_olas.h" | sed 's/namespace fh1::deko::lsfg/namespace fh1::deko::lsfg_antes/' > build/copia/olas_antes.h
git show "$C:src/renderer/fh1_dk_lsfg.cpp" | sed -E 's/namespace fh1::deko::lsfg /namespace fh1::deko::lsfg_antes /
s/#include "fh1_dk_lsfg.h"/#include "antes.h"/; s/#include "fh1_dk_lsfg_olas.h"/#include "olas_antes.h"/
s/^Reintento g_reintento/lsfg::Reintento g_reintento/
s/^( *)(ready = st.gen->RecordInput\(st.cmd, k\);)/\1BenchMarca(st.cmd, k, 0); \2 BenchMarca(st.cmd, k, 1);/
s/^( *)(Blit\(st.present_cmd, .*)$/\1BenchMarca(st.present_cmd, k, generated ? 2 : 4); \2/
s/^( *)(Submit\(st.present_queue, st.present_cmd\);)/\1BenchMarca(st.present_cmd, k, generated ? 3 : 5); \2/' > build/copia/lsfg_antes.cpp
[ "$(grep -c 'BenchMarca(st' build/copia/lsfg_antes.cpp)" = 3 ]
cat > build/copia/antes.h <<'H'
#include "fh1_dk_lsfg.h"
void BenchMarca(DkCmdBuf cmd, uint32_t k, uint32_t i);
namespace fh1::deko::lsfg_antes {
DkImage* BeginFrame(Dispositivo& disp, const Presentacion& cadena);
void BeginDraw(DkCmdBuf cmd);
void EndDraw(DkCmdBuf cmd);
void SubmitFrame(Dispositivo& disp, Presentacion& cadena);
void Shutdown();
}
H
cp $R/src/renderer/fh1_dk_lsfg.cpp build/copia/; cp $R/thirdparty/lsfg-deko3d/src/{binding,cache_format,cache_load,cache_store,dksh,error,image_graph,layout,schedule,sha256,shader_set,pe_resources,spirv_module}.cpp build/copia/
sed 's/"fh1_[a-z_]*ajustes[a-z_]*.h"\|"fh1_dk_nucleo.h"\|"fh1_dk_compilador.h"/"bench.h"/' -i build/copia/lsfg_antes.cpp build/copia/fh1_dk_lsfg.cpp
for s in kVs:vert kFsReal:frag kFsGenerado:frag; do n=${s%:*}; e=${s#*:}
  awk "/constexpr char $n\\[\\]/{p=1; sub(/.*R\"\\(/, \"\")} p{if (/^\\)\";/) exit; print}" $R/src/renderer/fh1_dk_lsfg.cpp > build/$n.$e
  $UAM -s $e -o romfs/$n.dksh build/$n.$e; done
make -s -j6 DEKO="${DEKO:--ldeko3d}"; ls -la lsfgbench.nro
