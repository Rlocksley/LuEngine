#version 460

// LuEngine 4-Shader Analytical SDF Suite (2/4): Soft Elevation Shadows, Blooms & Animated Halos.
// Paired with mesh2d_ui.vert. Registered in Pass 2 (TransparentGraphics2DPipelineConfig, cullMode = NONE).
//
// Uniform mapping (Component::Mesh2D):
//   color   glow / shadow color (linear RGBA)
//   params:
//     x  corner radius / chamfer size in pixels
//     y  margin in pixels (how much smaller the caster is than the quad)
//     z  softness (blur radius in pixels)
//     w  shapeKind * 4.0   (0=RoundRect, 20=Chamfer, 21=Hex, 22=Diamond)
//   extra:
//     x  pulseSpeed (> 0 enables camera.time sinusoidal breathing pulse)
//     y  shadowOffsetY (directional Y shift in pixels, e.g. +3.0 for drop shadows)
//     z  pulseMin (minimum pulse multiplier, default 0.55 when 0)
//     w  unused

layout(location = 0) in vec4 inColor;
layout(location = 1) in vec2 inUv;
layout(location = 2) flat in uint inTextureId;
layout(location = 3) flat in uint inMeshId;
layout(location = 4) in vec2 inClip;
layout(location = 5) in vec2 inLocal;
layout(location = 6) flat in vec2 inSize;
layout(location = 7) flat in vec4 inParams;
layout(location = 8) flat in vec4 inBorder;
layout(location = 9) flat in vec4 inExtra;

layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform Camera2DBuffer {
    mat4 viewProjection;
    mat4 view;
    vec2 position;
    vec2 screenSize;
    float zoom;
    float rotation;
    float deltaTime;
    float time;
} camera;

float sdRoundBox(vec2 p, vec2 b, float r) {
    r = min(r, min(b.x, b.y));
    vec2 q = abs(p) - b + vec2(r);
    return min(max(q.x, q.y), 0.0) + length(max(q, vec2(0.0))) - r;
}

float sdChamferBox(vec2 p, vec2 b, float c) {
    c = clamp(c, 0.0, min(b.x, b.y));
    vec2 q = abs(p) - b;
    return max(max(q.x, q.y), (q.x + q.y + c) * 0.70710678);
}

float sdHexagon(vec2 p, float r) {
    const vec3 k = vec3(-0.866025404, 0.5, 0.577350269);
    p = abs(p);
    p -= 2.0 * min(dot(k.xy, p), 0.0) * k.xy;
    p -= vec2(clamp(p.x, -k.z * r, k.z * r), r);
    return length(p) * sign(p.y);
}

float sdDiamond(vec2 p, vec2 b) {
    vec2 n = normalize(vec2(b.y, b.x));
    return dot(abs(p), n) - b.x * b.y / max(length(b), 1e-5);
}

void main() {
    vec2 fw = max(fwidth(inClip), vec2(1e-6));
    vec2 insideClip = min(inClip, vec2(1.0) - inClip) / fw;
    float clipAlpha = clamp(min(insideClip.x, insideClip.y) + 0.5, 0.0, 1.0);

    float radius = inParams.x;
    float margin = inParams.y;
    float soft = max(inParams.z, 1.0);
    int kind = int(floor((inParams.w + 2.0) / 4.0));

    float pulseSpeed = inExtra.x;
    float offsetY = inExtra.y;
    float pulseMin = inExtra.z > 0.001 ? inExtra.z : 0.55;

    vec2 p = (inLocal - vec2(0.5)) * inSize - vec2(0.0, offsetY);
    vec2 halfSize = max(inSize * 0.5 - vec2(margin), vec2(1.0));

    float d = 0.0;
    if (kind == 20) d = sdChamferBox(p, halfSize, radius);
    else if (kind == 21) d = sdHexagon(p, min(halfSize.x, halfSize.y));
    else if (kind == 22) d = sdDiamond(p, halfSize);
    else d = sdRoundBox(p, halfSize, radius);

    float t = clamp(0.5 - d / (soft * 2.0), 0.0, 1.0);
    float falloff = t * t * (3.0 - 2.0 * t);

    float pulse = 1.0;
    if (pulseSpeed > 0.001) {
        pulse = mix(pulseMin, 1.0, 0.5 + 0.5 * sin(camera.time * pulseSpeed * 6.2831853));
    }

    float alpha = inColor.a * falloff * pulse * clipAlpha;
    if (alpha < 0.004) discard;
    outColor = vec4(inColor.rgb, alpha);
}
