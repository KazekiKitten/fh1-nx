#version 460
// FH1-nx GPU probe: the baseline pass (one write per pixel), subtracted from nothing; reported for scale.
layout(location = 0) in vec4 v0;
layout(location = 0) out vec4 outColor;
void main() { outColor = v0; }
