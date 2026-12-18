layout(set = 0, binding = 0) uniform sampler2D colorTex;
layout(set = 0, binding = 1) uniform sampler2D blendTex;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 offs;
layout(location = 0) out vec4 outColor;
void main() { outColor = SMAANeighborhoodBlendingPS(uv, offs, colorTex, blendTex); }
