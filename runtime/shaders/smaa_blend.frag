layout(set = 0, binding = 0) uniform sampler2D edgesTex;
layout(set = 0, binding = 1) uniform sampler2D areaTex;
layout(set = 0, binding = 2) uniform sampler2D searchTex;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec2 pixcoord;
layout(location = 2) in vec4 offs[3];
layout(location = 0) out vec4 outWeights;
void main() { outWeights = SMAABlendingWeightCalculationPS(uv, pixcoord, offs, edgesTex, areaTex, searchTex, vec4(0.0)); }
