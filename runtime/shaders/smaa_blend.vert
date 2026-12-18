layout(location = 0) out vec2 uv;
layout(location = 1) out vec2 pixcoord;
layout(location = 2) out vec4 offs[3];
void main() {
    vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    uv = p; gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    SMAABlendingWeightCalculationVS(uv, pixcoord, offs);
}
