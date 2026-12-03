#version 460

// AAA Soft SDF Elevation Shadow, Outer Glow & Breathing Halo Shader (Pass 2 Transparent).
// Pair of mesh2d_ui.vert.
//
// Component::Mesh2D mapping:
//   color   shadow / glow RGBA (linear)
//   params  x = corner radius / chamfer size in pixels
//           y = margin in pixels (how much smaller the caster box is than this quad, giving blur room)
//           z = blur softness in pixels
//           w = shapeKind * 4.0 (0 = RoundRect, 20 = Chamfered Octagon, 21 = Hexagon, 22 = Diamond)
//   extra   x = pulseSpeed (radians/sec; 0 = static)
//           y = pulseAmplitude (0..0.5)
//           z = vertical shadow offset in pixels
//           w = unused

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
layout(location = 10) flat in float inTime;

layout(location = 0) out vec4 outColor;

float sdRoundBox(vec2 p, vec2 halfSize, float r) {
    r = min(r, min(halfSize.x, halfSize.y));
    vec2 q = abs(p) - halfSize + vec2(r);
    return min(max(q.x, q.y), 0.0) + length(max(q, vec2(0.0))) - r;
}

float sdChamferBox(vec2 p, vec2 b, float c) {
    c = clamp(c, 0.0, min(b.x, b.y));
    vec2 q = abs(p) - b;
    return max(max(q.x, q.y), (abs(p.x) + abs(p.y) - (b.x + b.y - c)) * 0.70710678);
}

float sdHexagon(vec2 p, float r, float cornerR) {
    const vec3 k = vec3(-0.866025404, 0.5, 0.577350269);
    float rr = min(cornerR, r * 0.35);
    float rad = max(r - rr, 1e-3);
    p = abs(p);
    p -= 2.0 * min(dot(k.xy, p), 0.0) * k.xy;
    p -= vec2(clamp(p.x, -k.z * rad, k.z * rad), rad);
    return length(p) * sign(p.y) - rr;
}

float sdDiamond(vec2 p, vec2 halfSize, float cornerR) {
    float rr = min(cornerR, min(halfSize.x, halfSize.y) * 0.35);
    vec2 b = max(halfSize - vec2(rr), vec2(1e-3));
    vec2 q = abs(p);
    float h = clamp((-2.0 * (q.x * b.x - q.y * b.y) + b.x * b.x - b.y * b.y) /
                    (b.x * b.x + b.y * b.y), -1.0, 1.0);
    float d = length(q - 0.5 * b * vec2(1.0 - h, 1.0 + h));
    float s = sign(q.x * b.y + q.y * b.x - b.x * b.y);
    return d * s - rr;
}

void main() {
    float radius = inParams.x;
    float margin = inParams.y;
    float soft = max(inParams.z, 1.0);
    int kind = int(floor((inParams.w + 2.0) / 4.0));

    float pulseSpeed = inExtra.x;
    float pulseAmp = inExtra.y;
    float offsetY = inExtra.z;

    vec2 p = (inLocal - vec2(0.5)) * inSize - vec2(0.0, offsetY);
    vec2 halfSize = max(inSize * 0.5 - vec2(margin), vec2(1.0));

    float d;
    if (kind == 20)      d = sdChamferBox(p, halfSize, radius);
    else if (kind == 21) d = sdHexagon(p, min(halfSize.x, halfSize.y), radius);
    else if (kind == 22) d = sdDiamond(p, halfSize, radius);
    else                 d = sdRoundBox(p, halfSize, radius);

    float t = clamp(0.5 - d / (soft * 2.0), 0.0, 1.0);
    float falloff = t * t * (3.0 - 2.0 * t);

    float pulse = 1.0;
    if (pulseSpeed > 0.001) {
        pulse = clamp(1.0 + pulseAmp * sin(inTime * pulseSpeed), 0.15, 1.5);
    }

    vec2 fw = max(fwidth(inClip), vec2(1e-6));
    vec2 inside = min(inClip, vec2(1.0) - inClip) / fw;
    float clipAlpha = clamp(min(inside.x, inside.y) + 0.5, 0.0, 1.0);

    float alpha = inColor.a * falloff * pulse * clipAlpha;
    if (alpha < 0.004) discard;
    outColor = vec4(inColor.rgb, alpha);
}
