#version 450
// FXAA: finds edges from the brightness around each pixel and blurs along them. Works on the finished picture, so it also smooths what the game's own filtering misses.
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(push_constant) uniform Params { vec2 rcp; } pc;   // 1 / size of the picture, in pixels
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
vec3 fetch(vec2 p) { return textureLod(tex, p, 0.0).rgb; }

void main() {
    vec3 rgbM  = fetch(uv);
    vec3 rgbNW = fetch(uv + vec2(-1.0, -1.0) * pc.rcp);
    vec3 rgbNE = fetch(uv + vec2( 1.0, -1.0) * pc.rcp);
    vec3 rgbSW = fetch(uv + vec2(-1.0,  1.0) * pc.rcp);
    vec3 rgbSE = fetch(uv + vec2( 1.0,  1.0) * pc.rcp);
    float lM = luma(rgbM), lNW = luma(rgbNW), lNE = luma(rgbNE), lSW = luma(rgbSW), lSE = luma(rgbSE);
    float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
    float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
    if (lMax - lMin < max(1.0 / 24.0, lMax * (1.0 / 8.0))) { outColor = vec4(rgbM, 1.0); return; }   // flat: nothing to smooth
    vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));
    float reduce = max((lNW + lNE + lSW + lSE) * (0.25 / 8.0), 1.0 / 128.0);
    float inv = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * inv, vec2(-8.0), vec2(8.0)) * pc.rcp;
    vec3 a = 0.5 * (fetch(uv + dir * (1.0 / 3.0 - 0.5)) + fetch(uv + dir * (2.0 / 3.0 - 0.5)));
    vec3 b = a * 0.5 + 0.25 * (fetch(uv + dir * -0.5) + fetch(uv + dir * 0.5));
    float lB = luma(b);
    outColor = vec4((lB < lMin || lB > lMax) ? a : b, 1.0);
}
