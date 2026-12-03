#version 460

// AAA Progress, Radial Ring, Liquid Orb (PoE), & Cooldown Sweep (WoW) SDF Shader (Pass 2 Transparent).
// Pair of mesh2d_ui.vert.
//
// Component::Mesh2D mapping:
//   color   primary fill RGBA (linear)
//   uvRect  secondary / end-gradient / leading-glow RGBA
//   params  x = progress (0..1)
//           y = cornerRadius px (Linear) | ringThickness px (Ring) | waveAmplitude px (LiquidOrb)
//           z = segments count (Linear)  | startAngle radians (Ring / CooldownSweep)
//           w = mode (0 = Linear Bar, 1 = Radial Ring, 2 = Liquid Orb, 3 = Radial Clock-Sweep Cooldown)
//   extra   x = shimmerSpeed / waveSpeed
//           y = glowIntensity (leading spark / fresnel rim)
//           z = clockwise (>= 0 clockwise, < 0 counter-clockwise)
//           w = inner bezel / border width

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

const float PI = 3.14159265359;
const float TWO_PI = 6.28318530718;

float sdRoundBox(vec2 p, vec2 halfSize, float r) {
    r = min(r, min(halfSize.x, halfSize.y));
    vec2 q = abs(p) - halfSize + vec2(r);
    return min(max(q.x, q.y), 0.0) + length(max(q, vec2(0.0))) - r;
}

float sdSegment(vec2 p, vec2 a, vec2 b) {
    vec2 pa = p - a;
    vec2 ba = b - a;
    float h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
    return length(pa - ba * h);
}

float coverage(float d, float aa) {
    return clamp(0.5 - d / aa, 0.0, 1.0);
}

void main() {
    vec2 p = (inLocal - vec2(0.5)) * inSize;
    float aa = max(max(length(dFdx(p)), length(dFdy(p))), 1e-4);

    vec2 fw = max(fwidth(inClip), vec2(1e-6));
    vec2 insideClip = min(inClip, vec2(1.0) - inClip) / fw;
    float clipAlpha = clamp(min(insideClip.x, insideClip.y) + 0.5, 0.0, 1.0);

    float progress = clamp(inParams.x, 0.0, 1.0);
    int mode = int(floor(inParams.w + 0.5));
    float speed = inExtra.x;
    float glowAmt = inExtra.y;
    float cwSign = inExtra.z >= 0.0 ? 1.0 : -1.0;

    // ---- Mode 0: Linear Progress Bar (segments + animated sheen + leading edge spark) ----
    if (mode == 0) {
        if (progress <= 0.0005) discard;
        float radius = inParams.y;
        float segments = inParams.z;
        vec2 halfSize = inSize * 0.5;
        float dBox = sdRoundBox(p, halfSize, radius);
        float boxCov = coverage(dBox, aa);

        float fillX = progress * inSize.x;
        float curX = inLocal.x * inSize.x;
        float fillCov = coverage(curX - fillX, aa);
        float mask = boxCov * fillCov;
        if (mask < 0.004) discard;

        vec3 endCol = inBorder.a > 0.001 ? inBorder.rgb : inColor.rgb * 1.25;
        vec3 rgb = mix(inColor.rgb, endCol, clamp(inLocal.x / max(progress, 0.01), 0.0, 1.0));

        // Top glossy bevel highlight
        float gloss = smoothstep(0.55, 0.0, inLocal.y) * 0.22;
        rgb += vec3(gloss);

        // Animated diagonal energy sheen
        if (speed > 0.001) {
            float wavePos = fract(inTime * speed * 0.35) * 1.6 - 0.3;
            float diag = inLocal.x - inLocal.y * 0.25;
            float sheen = exp(-pow((diag - wavePos) * 9.0, 2.0)) * 0.28;
            rgb += vec3(sheen);
        }

        // Leading edge spark
        if (glowAmt > 0.001 && progress < 0.995) {
            float edgeDist = abs(curX - fillX);
            float spark = exp(-edgeDist * 0.35) * glowAmt * 0.65;
            rgb += mix(endCol, vec3(1.0), 0.6) * spark;
        }

        // Segment divider notches
        if (segments >= 2.0) {
            float segW = inSize.x / segments;
            float distToTick = abs(fract(curX / segW + 0.5) - 0.5) * segW;
            float tickMask = coverage(distToTick - 0.9, aa);
            if (curX > segW * 0.5 && curX < inSize.x - segW * 0.5) {
                rgb *= (1.0 - 0.55 * tickMask);
            }
        }

        float alpha = inColor.a * mask * clipAlpha;
        if (alpha < 0.004) discard;
        outColor = vec4(rgb, alpha);
        return;
    }

    // ---- Mode 1: Radial Ring Gauge (Civ6 Turn Wheel / Circular Cast Ring) ----
    if (mode == 1) {
        if (progress <= 0.0005) discard;
        float thickness = max(inParams.y, 2.0);
        float startAngle = inParams.z; // radians; -PI/2 = 12 o'clock
        float rOuter = min(inSize.x, inSize.y) * 0.5 - 1.0;
        float rMid = max(rOuter - thickness * 0.5, 1.0);
        float halfT = thickness * 0.5;

        float angle = atan(p.y, p.x); // y down -> clockwise increases angle
        float rel = mod((angle - startAngle) * cwSign, TWO_PI);
        float sweep = progress * TWO_PI;

        float dRing = abs(length(p) - rMid) - halfT;
        float cov;
        if (progress >= 0.999) {
            cov = coverage(dRing, aa);
        } else {
            // Distance to angular arc + rounded endcaps
            float arcAngDist = max(rel - sweep, 0.0);
            float backAngDist = TWO_PI - rel;
            float angDist = min(arcAngDist, backAngDist);
            float inArc = (rel <= sweep) ? 1.0 : 0.0;
            float d = (inArc > 0.5) ? dRing : max(dRing, angDist * rMid);

            vec2 pStart = vec2(cos(startAngle), sin(startAngle)) * rMid;
            float endAng = startAngle + sweep * cwSign;
            vec2 pEnd = vec2(cos(endAng), sin(endAng)) * rMid;
            d = min(d, min(length(p - pStart) - halfT, length(p - pEnd) - halfT));
            cov = coverage(d, aa);
        }

        if (cov < 0.004) discard;
        float frac = clamp(rel / max(sweep, 0.001), 0.0, 1.0);
        vec3 endCol = inBorder.a > 0.001 ? inBorder.rgb : inColor.rgb * 1.3;
        vec3 rgb = mix(inColor.rgb, endCol, frac);
        if (glowAmt > 0.001 && progress < 0.999) {
            float endAng = startAngle + sweep * cwSign;
            vec2 pEnd = vec2(cos(endAng), sin(endAng)) * rMid;
            float tipGlow = exp(-length(p - pEnd) / max(thickness, 3.0)) * glowAmt * 0.6;
            rgb += vec3(tipGlow);
        }

        float alpha = inColor.a * cov * clipAlpha;
        if (alpha < 0.004) discard;
        outColor = vec4(rgb, alpha);
        return;
    }

    // ---- Mode 2: Liquid Orb / Globe (Path of Exile Life / Mana / ES Orbs) ----
    if (mode == 2) {
        float r = min(inSize.x, inSize.y) * 0.5 - 1.0;
        float dCircle = length(p) - r;
        float orbCov = coverage(dCircle, aa);
        if (orbCov < 0.004) discard;

        float waveAmp = inParams.y;
        float waveSpd = max(speed, 1.5);
        float fillLevelY = r - progress * (2.0 * r); // y points down: +r = bottom, -r = top
        float wave = 0.0;
        if (progress > 0.02 && progress < 0.98 && waveAmp > 0.01) {
            wave = sin(p.x * 0.075 + inTime * waveSpd) * waveAmp * 0.65 +
                   sin(p.x * 0.14 - inTime * waveSpd * 1.35) * waveAmp * 0.35;
        }

        float dLiquid = (fillLevelY + wave) - p.y; // negative = below surface (inside liquid)
        float liquidCov = coverage(dLiquid, aa);

        // Deep liquid gradient + caustic swirl
        float depthFrac = clamp((p.y - (fillLevelY + wave)) / max(2.0 * r, 1.0), 0.0, 1.0);
        vec3 deepCol = inColor.rgb * 0.42;
        vec3 brightCol = inBorder.a > 0.001 ? inBorder.rgb : inColor.rgb * 1.25;
        vec3 liquidRgb = mix(brightCol, deepCol, depthFrac);

        // Bright meniscus highlight right on the wave crest
        float meniscus = exp(-abs(dLiquid) * 0.45) * step(0.01, progress) * step(progress, 0.99);
        liquidRgb += mix(brightCol, vec3(1.0), 0.65) * meniscus * 0.55;

        // Spherical glass Fresnel rim & top-left specular crescent
        float radial = clamp(length(p) / max(r, 1.0), 0.0, 1.0);
        float fresnel = pow(radial, 3.0) * (0.28 + glowAmt * 0.25);
        vec2 specCenter = vec2(-0.32, -0.34) * r;
        float spec = exp(-pow(length(p - specCenter) / (0.36 * r), 2.0)) * 0.38;

        vec3 glassTint = vec3(0.04, 0.06, 0.09);
        vec3 rgb = mix(glassTint, liquidRgb, liquidCov);
        rgb += vec3(spec) + mix(brightCol, vec3(0.85, 0.92, 1.0), 0.5) * fresnel;

        float bodyAlpha = mix(inColor.a * 0.25, inColor.a, liquidCov);
        float alpha = clamp(bodyAlpha + spec * 0.5 + fresnel * 0.4, 0.0, 1.0) * orbCov * clipAlpha;
        if (alpha < 0.004) discard;
        outColor = vec4(rgb, alpha);
        return;
    }

    // ---- Mode 3: Radial Clock-Sweep Cooldown Overlay (WoW / PoE Action Bars) ----
    if (progress <= 0.0005) discard;
    float cornerR = inParams.y;
    float startAngle = inParams.z; // -PI/2 = 12 o'clock
    vec2 halfSize = inSize * 0.5;
    float dMask = sdRoundBox(p, halfSize, cornerR);
    float boxCov = coverage(dMask, aa);
    if (boxCov < 0.004) discard;

    float angle = atan(p.y, p.x);
    float rel = mod((angle - startAngle) * cwSign, TWO_PI);
    float sweep = progress * TWO_PI;

    float inSector = (progress >= 0.999) ? 1.0 : coverage((rel - sweep) * max(length(p), 1.0), aa);
    vec3 rgb = inColor.rgb;
    float alpha = inColor.a * inSector;

    // Crisp glowing sweep arm at the leading edge
    if (progress > 0.005 && progress < 0.995 && glowAmt > 0.001) {
        float armAng = startAngle + sweep * cwSign;
        float armLen = length(halfSize);
        float dArm = sdSegment(p, vec2(0.0), vec2(cos(armAng), sin(armAng)) * armLen);
        float armCov = coverage(dArm - 0.85, aa);
        vec3 armCol = inBorder.a > 0.001 ? inBorder.rgb : vec3(0.85, 0.95, 1.0);
        rgb = mix(rgb, armCol, armCov * glowAmt);
        alpha = max(alpha, armCov * glowAmt * 0.9);
    }

    float finalAlpha = alpha * boxCov * clipAlpha;
    if (finalAlpha < 0.004) discard;
    outColor = vec4(rgb, finalAlpha);
}
