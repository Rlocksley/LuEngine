#version 460
#extension GL_EXT_nonuniform_qualifier : require

layout(location = 0) in vec2 inLocalUv;
layout(location = 1) in vec2 inTexUv;
layout(location = 2) in vec4 inColor;
layout(location = 3) in vec4 inSecondaryColor;
layout(location = 4) in vec4 inBorderColor;
layout(location = 5) in vec4 inShapeParams;       // x=fill, y=delayedFill, z=cornerRadius, w=borderWidth
layout(location = 6) flat in uvec4 inMeta;       // x=kind, y=textureId, z=depthMode, w=flags
layout(location = 7) in vec2 inAspectAndFade;     // x=aspect, y=distFade
layout(location = 8) in float inXRayAlpha;

layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 3) uniform sampler2D textureArray[];
layout(set = 0, binding = 4) uniform sampler2D sceneDepthTex;

const float kPi = 3.14159265359;

// ------------------------------------------------------------------
// Analytical 2D SDF Primitives (anti-aliased via fwidth)
// ------------------------------------------------------------------
float sdRoundBox(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + vec2(r);
    return length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - r;
}

float sdSegment(vec2 p, vec2 a, vec2 b) {
    vec2 pa = p - a;
    vec2 ba = b - a;
    float h = clamp(dot(pa, ba) / max(dot(ba, ba), 0.00001), 0.0, 1.0);
    return length(pa - ba * h);
}

float sdArc(vec2 p, float r, float halfAngle) {
    vec2 sc = vec2(sin(halfAngle), cos(halfAngle));
    p.x = abs(p.x);
    return (sc.y * p.x > sc.x * p.y) ? length(p - sc * r) : abs(length(p) - r);
}

float sdHeart(vec2 p) {
    p.x = abs(p.x);
    p.y = -p.y + 0.35;
    if (p.y + p.x > 1.0) {
        return sqrt(dot(p - vec2(0.25, 0.75), p - vec2(0.25, 0.75))) - sqrt(2.0) / 4.0;
    }
    return sqrt(min(
        dot(p - vec2(0.0, 1.0), p - vec2(0.0, 1.0)),
        dot(p - 0.5 * max(p.x + p.y, 0.0), p - 0.5 * max(p.x + p.y, 0.0))
    )) * sign(p.x - p.y);
}

float sdStar5(vec2 p, float r, float rf) {
    const vec2 k1 = vec2(0.809016994375, -0.587785252292);
    const vec2 k2 = vec2(-k1.x, k1.y);
    p.x = abs(p.x);
    p -= 2.0 * max(dot(k1, p), 0.0) * k1;
    p -= 2.0 * max(dot(k2, p), 0.0) * k2;
    p.x = abs(p.x);
    p.y -= r;
    vec2 ba = rf * vec2(-k1.y, k1.x) - vec2(0.0, 1.0);
    float h = clamp(dot(p, ba) / dot(ba, ba), 0.0, r);
    return length(p - ba * h) * sign(p.y * ba.x - p.x * ba.y);
}

// Exclamation mark '!' in [-0.5..0.5]^2 (y down)
float sdExclamation(vec2 p) {
    float stem = sdSegment(p, vec2(0.0, -0.34), vec2(0.0, 0.12)) - 0.095;
    float dotD = length(p - vec2(0.0, 0.34)) - 0.095;
    return min(stem, dotD);
}

// Question mark '?' in [-0.5..0.5]^2 (y down)
float sdQuestion(vec2 p) {
    // Top curved hook (center near (0, -0.17))
    vec2 q = p - vec2(0.0, -0.17);
    float angle = atan(q.x, -q.y); // 0 at top, +CW
    float hook = 1.0;
    if (angle > -1.75 && angle < 2.25) {
        hook = abs(length(q) - 0.19) - 0.075;
    } else {
        vec2 endA = vec2(sin(-1.75), -cos(-1.75)) * 0.19;
        vec2 endB = vec2(sin(2.25), -cos(2.25)) * 0.19;
        hook = min(length(q - endA), length(q - endB)) - 0.075;
    }
    // Lower short stem curving to center
    float stem = sdSegment(p, vec2(0.145, -0.04), vec2(0.0, 0.09)) - 0.075;
    float neck = sdSegment(p, vec2(0.0, 0.09), vec2(0.0, 0.15)) - 0.075;
    float dotD = length(p - vec2(0.0, 0.34)) - 0.085;
    return min(min(hook, min(stem, neck)), dotD);
}

// Directional chevron arrow pointing right/up (y down)
float sdArrow(vec2 p) {
    float d1 = sdSegment(p, vec2(-0.22, -0.30), vec2(0.20, 0.0)) - 0.085;
    float d2 = sdSegment(p, vec2(0.20, 0.0), vec2(-0.22, 0.30)) - 0.085;
    return min(d1, d2);
}

vec4 evalBorderedSdf(float d, float borderWidth, vec4 fillCol, vec4 borderCol) {
    float aa = max(fwidth(d), 0.002);
    float outerAlpha = 1.0 - smoothstep(0.0, aa, d);
    if (borderWidth > 0.001) {
        float innerAlpha = 1.0 - smoothstep(-borderWidth - aa, -borderWidth + aa, d);
        vec3 col = mix(borderCol.rgb, fillCol.rgb, innerAlpha);
        float a = mix(borderCol.a, fillCol.a, innerAlpha) * outerAlpha;
        return vec4(col, a);
    }
    return vec4(fillCol.rgb, fillCol.a * outerAlpha);
}

void main() {
    uint kind = inMeta.x;
    uint texId = inMeta.y;
    float fillAmt = clamp(inShapeParams.x, 0.0, 1.0);
    float delayedAmt = clamp(inShapeParams.y, 0.0, 1.0);
    float cornerR = clamp(inShapeParams.z, 0.0, 0.5);
    float borderW = clamp(inShapeParams.w, 0.0, 0.25);
    float aspect = inAspectAndFade.x;
    float distFade = inAspectAndFade.y;

    vec4 result = vec4(0.0);

    if (kind == 0u) {
        // Texture / Emoji / Sprite Sheet
        vec4 texel = texture(textureArray[nonuniformEXT(texId)], inTexUv);
        result = texel * inColor;
    } else if (kind == 1u) {
        // SdfRoundedRect
        vec2 halfSize = vec2(0.5 * aspect, 0.5);
        vec2 p = (inLocalUv - 0.5) * vec2(aspect, 1.0);
        float d = sdRoundBox(p, halfSize, cornerR * min(halfSize.x, halfSize.y) * 2.0);
        result = evalBorderedSdf(d, borderW, inColor, inBorderColor);
    } else if (kind == 2u) {
        // SdfCircle (filled or ringed when borderW > 0)
        vec2 p = inLocalUv - 0.5;
        float d = length(p) - 0.46;
        result = evalBorderedSdf(d, borderW, inColor, inBorderColor);
    } else if (kind == 3u) {
        // SdfProgressBar (track + delayed white/gold damage bar + live fill + border)
        vec2 halfSize = vec2(0.5 * aspect, 0.5);
        vec2 p = (inLocalUv - 0.5) * vec2(aspect, 1.0);
        float r = cornerR * 0.5;
        float dOuter = sdRoundBox(p, halfSize, r);
        float aa = max(fwidth(dOuter), 0.002);
        float outerMask = 1.0 - smoothstep(0.0, aa, dOuter);

        vec3 rgb = inSecondaryColor.rgb;
        float alpha = inSecondaryColor.a;

        // Trailing delayed damage fill (soft warm white highlight)
        if (inLocalUv.x <= delayedAmt) {
            rgb = vec3(1.0, 0.92, 0.72);
            alpha = max(alpha, 0.95);
        }
        // Current live health fill
        if (inLocalUv.x <= fillAmt) {
            rgb = inColor.rgb;
            alpha = inColor.a;
        }
        // Border frame
        if (borderW > 0.001) {
            float innerMask = 1.0 - smoothstep(-borderW - aa, -borderW + aa, dOuter);
            rgb = mix(inBorderColor.rgb, rgb, innerMask);
            alpha = mix(inBorderColor.a, alpha, innerMask);
        }
        result = vec4(rgb, alpha * outerMask);
    } else if (kind == 4u) {
        // SdfRadialGauge
        vec2 p = inLocalUv - 0.5;
        float radius = 0.36;
        float thickness = max(borderW > 0.001 ? borderW : 0.08, 0.03);
        float dRing = abs(length(p) - radius) - thickness;
        float aa = max(fwidth(dRing), 0.003);
        float ringMask = 1.0 - smoothstep(0.0, aa, dRing);

        // Angle starts at top (0 = 12 o'clock) and sweeps clockwise [0..1]
        float ang = fract(atan(p.x, -p.y) / (2.0 * kPi));
        float fillMask = (ang <= fillAmt) ? 1.0 : 0.0;
        result = mix(inSecondaryColor, inColor, fillMask);
        result.a *= ringMask;
    } else if (kind == 5u) {
        // SdfQuestionMark '?'
        float d = sdQuestion(inLocalUv - 0.5);
        result = evalBorderedSdf(d, borderW, inColor, inBorderColor);
    } else if (kind == 6u) {
        // SdfExclamation '!'
        float d = sdExclamation(inLocalUv - 0.5);
        result = evalBorderedSdf(d, borderW, inColor, inBorderColor);
    } else if (kind == 7u) {
        // SdfHeart
        vec2 p = (inLocalUv - 0.5) * 1.15;
        float d = sdHeart(p);
        result = evalBorderedSdf(d, borderW, inColor, inBorderColor);
    } else if (kind == 8u) {
        // SdfStar
        vec2 p = vec2(inLocalUv.x - 0.5, 0.5 - inLocalUv.y);
        float d = sdStar5(p, 0.42, 0.42);
        result = evalBorderedSdf(d, borderW, inColor, inBorderColor);
    } else if (kind == 9u) {
        // SdfDiamond
        vec2 p = abs(inLocalUv - 0.5);
        float d = (p.x + p.y) - 0.38;
        result = evalBorderedSdf(d, borderW, inColor, inBorderColor);
    } else if (kind == 10u) {
        // SdfArrow
        float d = sdArrow(inLocalUv - 0.5);
        result = evalBorderedSdf(d, borderW, inColor, inBorderColor);
    }

    float finalAlpha = result.a * distFade;

    // Scene depth occlusion & X-Ray fade (Section 4)
    uint depthMode = inMeta.z;
    if (depthMode != 2u) {
        vec2 depthUv = gl_FragCoord.xy / max(vec2(textureSize(sceneDepthTex, 0)), vec2(1.0));
        float sceneDepth = texture(sceneDepthTex, clamp(depthUv, vec2(0.0), vec2(1.0))).r;
        bool occluded = (gl_FragCoord.z > sceneDepth + 0.0005);
        if (occluded) {
            if (depthMode == 0u) {
                discard; // DepthTested: cleanly hidden behind 3D geometry
            } else {
                finalAlpha *= clamp(inXRayAlpha, 0.0, 1.0); // DepthTestedXRay
            }
        }
    }

    if (finalAlpha < 0.004) {
        discard;
    }

    // Premultiplied alpha output
    outColor = vec4(result.rgb * finalAlpha, finalAlpha);
}
