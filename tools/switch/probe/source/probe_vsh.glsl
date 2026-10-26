#version 460
// FH1-nx GPU probe: a full-screen triangle that writes every interpolator location the translated FH1 pixel shaders
// read (TEXCOORD0-15 at 0-15, COLOR0-1 at 16-17, NORMAL0-2 at 18-20, TANGENT0 21, BINORMAL0 22, POSITION1 23), so
// each pixel shader runs its full path. The values vary across the screen so texture fetches walk the textures.

layout(location = 0) out vec4 v0;
layout(location = 1) out vec4 v1;
layout(location = 2) out vec4 v2;
layout(location = 3) out vec4 v3;
layout(location = 4) out vec4 v4;
layout(location = 5) out vec4 v5;
layout(location = 6) out vec4 v6;
layout(location = 7) out vec4 v7;
layout(location = 8) out vec4 v8;
layout(location = 9) out vec4 v9;
layout(location = 10) out vec4 v10;
layout(location = 11) out vec4 v11;
layout(location = 12) out vec4 v12;
layout(location = 13) out vec4 v13;
layout(location = 14) out vec4 v14;
layout(location = 15) out vec4 v15;
layout(location = 16) out vec4 v16;
layout(location = 17) out vec4 v17;
layout(location = 18) out vec4 v18;
layout(location = 19) out vec4 v19;
layout(location = 20) out vec4 v20;
layout(location = 21) out vec4 v21;
layout(location = 22) out vec4 v22;
layout(location = 23) out vec4 v23;

void main()
{
    vec2 uv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(uv * 2.0 - 1.0, 0.5, 1.0);
    vec4 a = vec4(uv, 1.0 - uv.x, 1.0);
    vec4 n = normalize(vec4(uv.x - 0.5, uv.y - 0.5, 1.0, 0.0));
    v0 = a; v1 = a * 2.0; v2 = a.yxzw; v3 = a * 4.0; v4 = a; v5 = a.zyxw; v6 = a; v7 = a * 8.0;
    v8 = a; v9 = a; v10 = a; v11 = a; v12 = a; v13 = a; v14 = a; v15 = a;
    v16 = vec4(0.5, 0.5, 0.5, 1.0); v17 = vec4(0.25, 0.5, 0.75, 1.0);
    v18 = n; v19 = n.yzxw; v20 = n.zxyw; v21 = n.yxzw; v22 = n.xzyw; v23 = a;
}
