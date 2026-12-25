#!/usr/bin/env bash
# Standalone Linux build + run script for FH1-nx GPU Pipeline Benchmark (Milestone 0).
set -euo pipefail

BENCH_DIR="$(cd "$(dirname "$0")" && pwd)"
FH1_ROOT="$(cd "$BENCH_DIR/../../.." && pwd)"
PORT_ROOT="$(cd "$FH1_ROOT/.." && pwd)"
SDK_DIR="${SDK_DIR:-$PORT_ROOT/sdk-fh1nx}"
REPLAY_SRC="$FH1_ROOT/tools/switch/replay/source"
RENDERER_DIR="$FH1_ROOT/src/renderer"
APP_SRC="$FH1_ROOT/app/src"
PINYON_DIR="$FH1_ROOT/app/pinyon"
BUILD_DIR="$FH1_ROOT/out/bench/gpu_pipeline_bench"
OBJ_DIR="$BUILD_DIR/obj"
BIN="$BUILD_DIR/gpu_pipeline_bench"

mkdir -p "$OBJ_DIR"

CXX="${CXX:-g++}"
CC="${CC:-gcc}"
JOBS="${JOBS:-$(nproc)}"

COMMON_FLAGS=(
  -O3 -std=c++23 -pthread
  -DSPDLOG_FMT_EXTERNAL -DFMT_HEADER_ONLY
  -DXXH_FORCE_MEMORY_ACCESS=0
  -DFH1_REPLAY -DNX -DNDEBUG
  -fno-threadsafe-statics
  -Wno-deprecated-declarations -Wno-unused-parameter -Wno-missing-field-initializers
  -I"$BENCH_DIR/compat"
  -I"$BENCH_DIR"
  -I/opt/devkitpro/libnx/include
  -I"$REPLAY_SRC"
  -I"$RENDERER_DIR"
  -I"$APP_SRC"
  -I"$PINYON_DIR/src"
  -I"$PINYON_DIR/include"
  -I"$SDK_DIR"
  -I"$SDK_DIR/include"
  -I"$SDK_DIR/src/graphics"
  -I"$SDK_DIR/thirdparty/fmt/include"
  -I"$SDK_DIR/thirdparty/spdlog/include"
  -I"$SDK_DIR/thirdparty/xxHash"
  -I"$SDK_DIR/thirdparty/simde"
  -I"$SDK_DIR/thirdparty/simde/simde"
  -I"$SDK_DIR/thirdparty/tomlplusplus/include"
  -I"$SDK_DIR/thirdparty/renderdoc"
  -I"$FH1_ROOT/thirdparty/lsfg-deko3d/include"
  -I"$FH1_ROOT/out/nx-wave3/rexglue-sdk/include"
)

# Real production sources (decoder + recorder + renderer) + bench harness
SOURCES=(
  "$BENCH_DIR/mock_deko3d.cpp"
  "$BENCH_DIR/mock_compilador.cpp"
  "$BENCH_DIR/bench_stubs.cpp"
  "$BENCH_DIR/bench_inspector.cpp"
  "$BENCH_DIR/synthetic_race.cpp"
  "$BENCH_DIR/main.cpp"
  "$REPLAY_SRC/volcado.cpp"
  "$REPLAY_SRC/anillo.cpp"
  "$RENDERER_DIR/fh1_dk_nucleo.cpp"
  "$RENDERER_DIR/fh1_dk_dibujos.cpp"
  "$RENDERER_DIR/fh1_dk_destinos.cpp"
  "$RENDERER_DIR/fh1_dk_geometria.cpp"
  "$RENDERER_DIR/fh1_dk_texturas.cpp"
  "$RENDERER_DIR/fh1_dk_rain.cpp"
  "$RENDERER_DIR/fh1_dk_snow_ground.cpp"
  "$RENDERER_DIR/fh1_dk_snowfall.cpp"
  "$RENDERER_DIR/fh1_dk_lightning.cpp"
  "$RENDERER_DIR/fh1_dk_smaa.cpp"
  "$RENDERER_DIR/fh1_dk_shaders.cpp"
  "$RENDERER_DIR/fh1_dk_cache_dksh.cpp"
  "$RENDERER_DIR/fh1_dk_entrada.cpp"
  "$RENDERER_DIR/fh1_dk_libc.cpp"
  "$RENDERER_DIR/fh1_nativo_shaders.cpp"
  "$RENDERER_DIR/fh1_shader_library.cpp"
  "$APP_SRC/fh1_dk_graphics.cpp"
  "$SDK_DIR/src/graphics/command_processor.cpp"
  "$SDK_DIR/src/graphics/d3d_list_compiler.cpp"
  "$SDK_DIR/src/graphics/d3d_draw_path.cpp"
  "$SDK_DIR/src/graphics/d3d_shader_cache.cpp"
  "$SDK_DIR/src/graphics/d3d_census_decoder.cpp"
  "$SDK_DIR/src/graphics/fh1_depth_overwrite.cpp"
  "$SDK_DIR/src/graphics/fh1_edram_resolve.cpp"
  "$SDK_DIR/src/graphics/flags.cpp"
  "$SDK_DIR/src/graphics/register_file.cpp"
  "$SDK_DIR/src/graphics/registers.cpp"
  "$SDK_DIR/src/graphics/graphics_system.cpp"
  "$SDK_DIR/src/graphics/xenos.cpp"
  "$SDK_DIR/src/graphics/pipeline/shader/shader.cpp"
  "$SDK_DIR/src/graphics/pipeline/texture/info_formats.cpp"
  "$SDK_DIR/src/graphics/pipeline/texture/util.cpp"
  "$SDK_DIR/src/graphics/util/draw.cpp"
  "$SDK_DIR/src/core/memory.cpp"
  "$SDK_DIR/src/core/ring_buffer.cpp"
  "$BENCH_DIR/bench_cvar.cpp"
  "$BENCH_DIR/bench_link_stubs.cpp"
)

objs=()
pids=()

compile_one() {
  local src="$1"
  local obj="$2"
  local extra=()
  if [[ "$src" == "$BENCH_DIR/bench_inspector.cpp" || "$src" == "$BENCH_DIR/bench_stubs.cpp" ]]; then
    extra+=(-fno-access-control)
  fi
  if [[ "$src" == "$SDK_DIR/src/graphics/command_processor.cpp" || "$src" == "$SDK_DIR/src/graphics/d3d_list_compiler.cpp" || "$src" == "$SDK_DIR/src/core/memory.cpp" ]]; then
    extra+=(-msse4.2)
  fi
  local dep="$obj.d"
  local needs_build=0
  if [[ "${REBUILD:-0}" == "1" || ! -f "$obj" || "$src" -nt "$obj" || ! -f "$dep" ]]; then
    needs_build=1
  else
    # Check header dependencies recorded in .d file
    while IFS= read -r h; do
      if [[ -n "$h" && -f "$h" && "$h" -nt "$obj" ]]; then
        needs_build=1
        break
      fi
    done < <(tr '\\' ' ' < "$dep" | tr ' ' '\n' | grep -E '\.(h|hpp|inl)$' || true)
  fi
  if [[ "$needs_build" == "1" ]]; then
    echo "  CXX $(basename "$src")"
    "$CXX" "${COMMON_FLAGS[@]}" "${extra[@]}" -MMD -MF "$dep" -c "$src" -o "$obj"
  fi
}

echo "Building gpu_pipeline_bench ($JOBS jobs)..."
for src in "${SOURCES[@]}"; do
  rel="${src#$PORT_ROOT/}"
  safe="${rel//\//_}"
  obj="$OBJ_DIR/${safe%.cpp}.o"
  objs+=("$obj")
  compile_one "$src" "$obj" &
  pids+=($!)
  if (( ${#pids[@]} >= JOBS )); then
    wait "${pids[0]}"
    pids=("${pids[@]:1}")
  fi
done
for pid in "${pids[@]}"; do
  wait "$pid"
done

echo "  CC  xxhash.c"
if [[ ! -f "$OBJ_DIR/xxhash.o" ]]; then
  "$CC" -O3 -DXXH_FORCE_MEMORY_ACCESS=0 -c "$SDK_DIR/thirdparty/xxHash/xxhash.c" -o "$OBJ_DIR/xxhash.o"
fi
objs+=("$OBJ_DIR/xxhash.o")

echo "  LINK $BIN"
"$CXX" -O3 -pthread "${objs[@]}" -lzstd -o "$BIN"

if [[ "${BUILD_ONLY:-0}" == "1" ]]; then
  echo "Build complete: $BIN"
  exit 0
fi

if command -v setarch >/dev/null 2>&1 && [[ "${BENCH_KEEP_ASLR:-0}" != "1" ]]; then
  exec setarch "$(uname -m)" -R "$BIN" "$@"
fi
exec "$BIN" "$@"
