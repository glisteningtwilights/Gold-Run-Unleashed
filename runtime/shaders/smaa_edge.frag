layout(set = 0, binding = 0) uniform sampler2D colorTex;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 offs[3];
layout(location = 0) out vec2 outEdges;
void main() { outEdges = SMAALumaEdgeDetectionPS(uv, offs, colorTex); }
