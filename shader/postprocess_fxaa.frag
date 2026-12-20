#version 460

layout(location = 0) in vec2 inUv;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D sceneColor;

layout(push_constant) uniform PostProcessPush {
    vec2 rcpScreenSize;
    float fxaaSpanMax;
    float fxaaReduceMul;
    float fxaaReduceMin;
    uint enableFxaa;
} pc;

float fxaaLuma(vec3 rgb) {
    return dot(rgb, vec3(0.299, 0.587, 0.114));
}

void main() {
    vec3 rgbM = texture(sceneColor, inUv).rgb;
    if (pc.enableFxaa == 0u) {
        outColor = vec4(rgbM, 1.0);
        return;
    }

    vec2 rcp = pc.rcpScreenSize;
    vec3 rgbNW = texture(sceneColor, inUv + vec2(-1.0, -1.0) * rcp).rgb;
    vec3 rgbNE = texture(sceneColor, inUv + vec2( 1.0, -1.0) * rcp).rgb;
    vec3 rgbSW = texture(sceneColor, inUv + vec2(-1.0,  1.0) * rcp).rgb;
    vec3 rgbSE = texture(sceneColor, inUv + vec2( 1.0,  1.0) * rcp).rgb;

    float lumaNW = fxaaLuma(rgbNW);
    float lumaNE = fxaaLuma(rgbNE);
    float lumaSW = fxaaLuma(rgbSW);
    float lumaSE = fxaaLuma(rgbSE);
    float lumaM  = fxaaLuma(rgbM);

    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));

    // Early out on flat regions (no edge contrast).
    if ((lumaMax - lumaMin) < max(0.0312, lumaMax * 0.125)) {
        outColor = vec4(rgbM, 1.0);
        return;
    }

    vec2 dir;
    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
    dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));

    float dirReduce = max(
        (lumaNW + lumaNE + lumaSW + lumaSE) * (0.25 * pc.fxaaReduceMul),
        pc.fxaaReduceMin
    );
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);

    dir = clamp(dir * rcpDirMin, vec2(-pc.fxaaSpanMax), vec2(pc.fxaaSpanMax)) * rcp;

    vec3 rgbA = 0.5 * (
        texture(sceneColor, inUv + dir * (1.0 / 3.0 - 0.5)).rgb +
        texture(sceneColor, inUv + dir * (2.0 / 3.0 - 0.5)).rgb
    );
    vec3 rgbB = rgbA * 0.5 + 0.25 * (
        texture(sceneColor, inUv + dir * -0.5).rgb +
        texture(sceneColor, inUv + dir *  0.5).rgb
    );

    float lumaB = fxaaLuma(rgbB);
    vec3 finalRgb = (lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB;
    outColor = vec4(finalRgb, 1.0);
}
