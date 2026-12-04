#version 460

// LuEngine 4-Shader Analytical SDF Suite (3/4): Linear Bars, Segmented Meters, Radial Rings, Liquid Orbs & Cooldown Sweeps.
// Paired with mesh2d_ui.vert. Registered in Pass 2 (TransparentGraphics2DPipelineConfig).
//
// Uniform mapping (Component::Mesh2D):
//   color   primary fill color (linear RGBA)
//   uvRect  secondary / end-gradient or glow color (linear RGBA)
//   params:
//     x  progress (0..1)
//     y  mode: 0 = LinearBar, 1 = RadialRing, 2 = LiquidOrb, 3 = CooldownSweep
//     z  cornerRadius (LinearBar) | thickness in px (RadialRing) | waveAmplitude (LiquidOrb) | clockwise (+/-1 CooldownSweep)
//     w  segments (LinearBar)     | startAngle rad (RadialRing)  | shimmerSpeed (LiquidOrb)  | startAngle rad (CooldownSweep)
//   extra:
//     x  shimmerSpeed (LinearBar) | clockwise (RadialRing)       | rimGlowStrength (Orb)     | leadingGlowStrength (Sweep)
//     y  leadingSpark (LinearBar) | bgAlpha (RadialRing)         | liquidTintMix (Orb)       | unused
//     z  unused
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

const float PI = 3.14159265359;
const float TAU = 6.28318530718;

float sdRoundBox(vec2 p, vec2 b, float r) {
    r = min(r, min(b.x, b.y));
    vec2 q = abs(p) - b + vec2(r);
    return min(max(q.x, q.y), 0.0) + length(max(q, vec2(0.0))) - r;
}

float coverage(float d, float aa) {
    return clamp(0.5 - d / aa, 0.0, 1.0);
}

void main() {
    vec2 fw = max(fwidth(inClip), vec2(1e-6));
    vec2 insideClip = min(inClip, vec2(1.0) - inClip) / fw;
    float clipAlpha = clamp(min(insideClip.x, insideClip.y) + 0.5, 0.0, 1.0);

    float progress = clamp(inParams.x, 0.0, 1.0);
    int mode = int(floor(inParams.y + 0.5));
    vec2 p = (inLocal - vec2(0.5)) * inSize;
    float aa = max(max(length(dFdx(p)), length(dFdy(p))), 1e-4);

    vec4 colA = inColor;
    vec4 colB = (inBorder.a > 0.001) ? inBorder : inColor;

    if (mode == 0) {
        // Linear Bar with animated diagonal sheen, leading spark, and segment dividers
        float radius = inParams.z;
        float segments = inParams.w;
        float shimmerSpeed = inExtra.x;
        float sparkStrength = inExtra.y;

        float boxD = sdRoundBox(p, inSize * 0.5, radius);
        float mask = coverage(boxD, aa);
        float fillX = progress * inSize.x;
        float fillMask = coverage(inLocal.x * inSize.x - fillX, aa);

        vec3 rgb = mix(colA.rgb, colB.rgb, clamp(inLocal.x / max(progress, 1e-3), 0.0, 1.0));
        // Subtle vertical bevel
        rgb *= (1.06 - 0.14 * clamp(inLocal.y, 0.0, 1.0));

        // Animated diagonal sheen wave
        if (shimmerSpeed > 0.001 && progress > 0.005) {
            float wavePos = fract(camera.time * shimmerSpeed) * 1.8 - 0.4;
            float diag = inLocal.x - inLocal.y * 0.25;
            float sheen = exp(-pow((diag - wavePos) * 8.0, 2.0)) * 0.28;
            rgb += vec3(sheen);
        }

        // Bright leading-edge energy spark
        if (sparkStrength > 0.001 && progress > 0.01 && progress < 0.995) {
            float distToEdge = abs(inLocal.x * inSize.x - fillX);
            float spark = exp(-distToEdge * 0.35) * sparkStrength;
            rgb += vec3(0.95, 0.98, 1.0) * spark;
        }

        // Vertical segment dividers
        if (segments >= 2.0) {
            float segPos = inLocal.x * segments;
            float distToTick = abs(fract(segPos + 0.5) - 0.5) * (inSize.x / segments);
            float tickMask = 1.0 - smoothstep(0.6, 1.4, distToTick);
            if (inLocal.x > 0.01 && inLocal.x < 0.99) {
                rgb *= mix(1.0, 0.25, tickMask);
            }
        }

        float alpha = colA.a * mask * fillMask * clipAlpha;
        if (alpha < 0.004) discard;
        outColor = vec4(rgb, alpha);
        return;
    }

    float rOuter = min(inSize.x, inSize.y) * 0.5;
    float distCenter = length(p);

    if (mode == 1) {
        // Radial Ring Gauge
        float thickness = max(inParams.z, 2.0);
        float startAngle = inParams.w;
        bool clockwise = (inExtra.x >= 0.0);

        float rMid = rOuter - thickness * 0.5;
        float ringD = abs(distCenter - rMid) - thickness * 0.5;
        float ringMask = coverage(ringD, aa);

        // Angle measured from 12 o'clock (-Y)
        float ang = atan(p.x, -p.y) - startAngle;
        if (!clockwise) ang = -ang;
        ang = mod(ang + TAU, TAU);
        float normAng = ang / TAU;

        float sweepMask = (progress >= 0.999) ? 1.0 : (progress <= 0.001 ? 0.0 : coverage((normAng - progress) * rMid * TAU, aa));

        vec3 rgb = mix(colA.rgb, colB.rgb, normAng / max(progress, 1e-3));
        float alpha = colA.a * ringMask * sweepMask * clipAlpha;
        if (alpha < 0.004) discard;
        outColor = vec4(rgb, alpha);
        return;
    }

    if (mode == 2) {
        // Liquid Orb / Globe (dual-sine animated meniscus + fresnel rim + top gloss)
        float waveAmp = max(inParams.z, 0.015);
        float waveSpeed = (inParams.w > 0.001) ? inParams.w : 2.2;
        float rimStrength = (inExtra.x > 0.001) ? inExtra.x : 0.45;

        float circleD = distCenter - rOuter;
        float circleMask = coverage(circleD, aa);

        vec2 np = p / max(rOuter, 1.0); // -1..1
        float fillLevel = 1.0 - 2.0 * progress; // +1 bottom -> -1 top
        float wave = sin(np.x * 5.0 + camera.time * waveSpeed) * waveAmp
                   + sin(np.x * 9.0 - camera.time * waveSpeed * 1.4) * (waveAmp * 0.5);
        float meniscusY = fillLevel + wave * (1.0 - abs(fillLevel) * 0.85);
        float liquidMask = coverage((meniscusY - np.y) * rOuter, aa);

        // Meniscus highlight band
        float surfaceGlow = exp(-abs(np.y - meniscusY) * 14.0) * 0.45 * step(0.01, progress) * step(progress, 0.99);

        // Radial shading + Fresnel rim + glossy specular highlight
        float radial = clamp(length(np), 0.0, 1.0);
        vec3 baseRgb = mix(colB.rgb, colA.rgb, smoothstep(-0.8, 0.8, np.y));
        baseRgb *= (1.15 - 0.45 * radial * radial);
        baseRgb += colB.rgb * pow(radial, 3.0) * rimStrength + vec3(surfaceGlow);

        // Top-left glass gloss
        float gloss = smoothstep(0.45, 0.0, length((np - vec2(-0.28, -0.35)) * vec2(1.0, 1.6))) * 0.35;
        vec3 rgb = baseRgb + vec3(gloss);

        float alpha = colA.a * circleMask * liquidMask * clipAlpha;
        if (alpha < 0.004) discard;
        outColor = vec4(rgb, alpha);
        return;
    }

    // Mode 3: Radial Clock-Sweep Cooldown Overlay (clockwise from 12 o'clock + glowing leading arm)
    bool clockwise = (inParams.z >= 0.0);
    float startAngle = inParams.w;
    float glowStrength = (inExtra.x > 0.001) ? inExtra.x : 0.75;

    float ang = atan(p.x, -p.y) - startAngle;
    if (!clockwise) ang = -ang;
    ang = mod(ang + TAU, TAU);
    float normAng = ang / TAU;

    // Cooldown covers remaining fraction [0 .. progress]
    float arcDist = (normAng - progress) * max(distCenter, 1.0) * TAU;
    float sectorMask = (progress >= 0.999) ? 1.0 : (progress <= 0.001 ? 0.0 : coverage(arcDist, aa));

    // Crisp glowing leading arm along angle = progress * TAU
    float armGlow = 0.0;
    if (progress > 0.005 && progress < 0.995) {
        float armAngle = progress * TAU + startAngle;
        vec2 armDir = clockwise ? vec2(sin(armAngle), -cos(armAngle)) : vec2(-sin(armAngle), -cos(armAngle));
        float proj = dot(p, armDir);
        if (proj > 0.0) {
            float perpDist = abs(dot(p, vec2(-armDir.y, armDir.x)));
            armGlow = exp(-perpDist * 0.55) * glowStrength;
        }
    }

    vec3 rgb = colA.rgb + colB.rgb * armGlow;
    float alpha = clamp(colA.a * sectorMask + armGlow * 0.65, 0.0, 1.0) * clipAlpha;
    if (alpha < 0.004) discard;
    outColor = vec4(rgb, alpha);
}
