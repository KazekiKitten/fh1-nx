#!/bin/bash
# Compiles the shaders with the PC's uam (the console's flags) into romfs/ and builds fh1gpubench.nro.
#   usage: PICTURE=<screenshot> build.sh [folder of the GLSL package]
set -e
cd "$(dirname "$0")"; R=../..; UAM=$R/out/host/uam/uam
NEW=${1:-$R/.local/shaders/deko3d2/glsl_w7}
export UAM_BANJO_FLAGS=$((1471|2048|8192|65536|1048576|4194304|8388608))
mkdir -p romfs build/glsl
# The variant the game's heavy frames use: alpha test off (903 = ALWAYS + 1), texture sizes from the UBO (908 = 1).
D='#define SPIRV_CROSS_CONSTANT_ID_903 8u\n#define SPIRV_CROSS_CONSTANT_ID_908 1u'
ps() { sed "1a $D" "$2" > build/glsl/$1.frag; $UAM -s frag -o romfs/$1.dksh build/glsl/$1.frag; }
ps n764_w7 $NEW/ps_3290EE18EEC71B83.glsl
ps n597_w7 $NEW/ps_278E4E2A49C439D5.glsl
ps n799_w7 $NEW/ps_35076E2B9582211B.glsl
ps n2530_w7 $NEW/ps_A5CFB3E6F560E782.glsl
ps n1194_w7 $NEW/ps_4E1DE3C16B190559.glsl
python3 extract.py build/glsl romfs "${PICTURE:?a 1280x720 screenshot of the game}"   # the renderer's own shaders and SMAA's textures
sed '1a #define SPIRV_CROSS_CONSTANT_ID_909 1u' build/glsl/n1194_w7.frag > build/glsl/n1194_ez.frag
for f in n1194_ez smaa_r2 smaa_r0 copia_color copia_z smaa_a0 smaa_1 smaa_a2 smaa_b0 smaa_b2; do $UAM -s frag -o romfs/$f.dksh build/glsl/$f.frag; done
cat > build/glsl/plano.frag <<'V'
#version 460
layout(location = 0) out vec4 o;
void main() { o = vec4(0.0); }
V
cat > build/glsl/rampa_z.frag <<'V'
#version 460
void main() { gl_FragDepth = float((uint(gl_FragCoord.y) * 1280u + uint(gl_FragCoord.x)) * 18u + 215u) / 16777215.0; }
V
for f in plano rampa_z; do $UAM -s frag -o romfs/$f.dksh build/glsl/$f.frag; done
cat > build/glsl/full.vert <<'V'
#version 460
layout(location = 0) out vec4 o0; layout(location = 1) out vec4 o1; layout(location = 2) out vec4 o2; layout(location = 3) out vec4 o3;
void main() {  // eight vertical strips (48 vertices) or, with 6, one quad: the instance's vertex count is not known,
  int strips = (gl_InstanceID + gl_BaseInstance) == 0 ? 8 : 1;  // so the quad is drawn as instance 1
  int s = gl_VertexID / 6, k = gl_VertexID % 6;
  vec2 c = vec2((k == 1 || k == 2 || k == 4) ? 1.0 : 0.0, (k == 2 || k == 4 || k == 5) ? 1.0 : 0.0);
  vec2 uv = vec2((float(s) + c.x) / float(strips), c.y);
  o0 = vec4(uv, uv * vec2(1280.0, 720.0)); o1 = vec4(uv, uv); o2 = o1; o3 = o1;
  gl_Position = vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.5, 1.0);
}
V
$UAM -s vert -o romfs/full_vsh.dksh build/glsl/full.vert
make -s; ls -la fh1gpubench.nro
