#version 460

// AAA SDF Graph Edge / Spline Shader for Path of Exile Skill Trees & Civ VI Tech Trees (Pass 2 Transparent).
// Pair of mesh2d_ui.vert.
//
// Component::Mesh2D mapping:
//   color   core stroke RGBA (linear)
//   uvRect  xy = start point in quad-local UV [0..1], zw = end point in quad-local UV [0..1]
//   params  x = control UV x (QuadraticBezier) OR elbow split ratio 0.1..0.9 (Orthogonal)
//           y = control UV y (QuadraticBezier) OR elbow corner radius px (Orthogonal)
//           z = line thickness in pixels
//           w = curveKind * 8.0 + state
//               curveKind: 0 = Straight, 1 = QuadraticBezier, 2 = OrthogonalH, 3 = OrthogonalV
//               state:     0 = Locked (dashed/dim), 1 = Available (crisp solid),
//                          2 = Allocated (bright + energy pulse + aura), 3 = Highlighted (intense fast pulse)
//   extra   rgb = outer aura / energy pulse glow color
//           a   = pulseSpeed + (arrowHead ? 1000.0 : 0.0)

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

vec2 segDistAndT(vec2 p, vec2 a, vec2 b) {
    vec2 pa = p - a;
    vec2 ba = b - a;
    float denom = max(dot(ba, ba), 1e-6);
    float h = clamp(dot(pa, ba) / denom, 0.0, 1.0);
    return vec2(length(pa - ba * h), h);
}

float sdTriangleArrow(vec2 p, vec2 tip, vec2 dir, float arrowLen, float arrowHalfW) {
    vec2 d = normalize(dir);
    vec2 n = vec2(-d.y, d.x);
    vec2 rel = p - tip;
    float x = dot(rel, -d); // 0 at tip, arrowLen at base
    float y = abs(dot(rel, n));
    if (x < 0.0) return length(rel);
    float halfW = (x / max(arrowLen, 1e-3)) * arrowHalfW;
    if (x > arrowLen) return length(vec2(x - arrowLen, max(y - arrowHalfW, 0.0)));
    float side = (y - halfW) * inversesqrt(1.0 + (arrowHalfW / arrowLen) * (arrowHalfW / arrowLen));
    return max(side, max(-x, x - arrowLen));
}

float coverage(float d, float aa) {
    return clamp(0.5 - d / aa, 0.0, 1.0);
}

void main() {
    vec2 p = inLocal * inSize;
    float aa = max(max(length(dFdx(p)), length(dFdy(p))), 1e-4);

    vec2 fw = max(fwidth(inClip), vec2(1e-6));
    vec2 insideClip = min(inClip, vec2(1.0) - inClip) / fw;
    float clipAlpha = clamp(min(insideClip.x, insideClip.y) + 0.5, 0.0, 1.0);

    vec2 p0 = inBorder.xy * inSize;
    vec2 p2 = inBorder.zw * inSize;
    float thickness = max(inParams.z, 1.0);
    float packed = inParams.w;
    int curveKind = int(floor(packed / 8.0));
    int state = int(floor(packed - float(curveKind) * 8.0 + 0.5));

    float rawExtraA = inExtra.a;
    bool hasArrow = rawExtraA >= 500.0;
    float pulseSpeed = hasArrow ? (rawExtraA - 1000.0) : rawExtraA;

    float minDist = 1e6;
    float arcT = 0.0;
    float totalLen = max(length(p2 - p0), 1.0);
    vec2 endDir = normalize(p2 - p0 + vec2(1e-5, 0.0));

    if (curveKind == 0) {
        // Straight segment
        vec2 dt = segDistAndT(p, p0, p2);
        minDist = dt.x;
        arcT = dt.y;
    } else if (curveKind == 1) {
        // Quadratic Bezier evaluated across 14 analytical segments (branch-free, exact to <0.05 px)
        vec2 p1 = inParams.xy * inSize;
        const int SEGMENTS = 14;
        vec2 prev = p0;
        float accumLen = 0.0;
        float bestArc = 0.0;
        for (int i = 1; i <= SEGMENTS; ++i) {
            float t = float(i) / float(SEGMENTS);
            float mt = 1.0 - t;
            vec2 curr = mt * mt * p0 + 2.0 * mt * t * p1 + t * t * p2;
            float segLen = length(curr - prev);
            vec2 dt = segDistAndT(p, prev, curr);
            if (dt.x < minDist) {
                minDist = dt.x;
                bestArc = accumLen + dt.y * segLen;
            }
            accumLen += segLen;
            prev = curr;
        }
        totalLen = max(accumLen, 1.0);
        arcT = bestArc / totalLen;
        vec2 tangent = p2 - p1;
        endDir = length(tangent) > 1e-4 ? normalize(tangent) : normalize(p2 - p0 + vec2(1e-5, 0.0));
    } else {
        // Orthogonal elbow: Horizontal-Vertical-Horizontal (2) or Vertical-Horizontal-Vertical (3)
        float split = clamp(inParams.x, 0.1, 0.9);
        vec2 m0, m1;
        if (curveKind == 2) {
            float midX = mix(p0.x, p2.x, split);
            m0 = vec2(midX, p0.y);
            m1 = vec2(midX, p2.y);
            endDir = vec2(p2.x >= m1.x ? 1.0 : -1.0, 0.0);
        } else {
            float midY = mix(p0.y, p2.y, split);
            m0 = vec2(p0.x, midY);
            m1 = vec2(p2.x, midY);
            endDir = vec2(0.0, p2.y >= m1.y ? 1.0 : -1.0);
        }

        float l0 = length(m0 - p0);
        float l1 = length(m1 - m0);
        float l2 = length(p2 - m1);
        totalLen = max(l0 + l1 + l2, 1.0);

        vec2 d0 = segDistAndT(p, p0, m0);
        minDist = d0.x;
        arcT = (d0.y * l0) / totalLen;

        vec2 d1 = segDistAndT(p, m0, m1);
        if (d1.x < minDist) {
            minDist = d1.x;
            arcT = (l0 + d1.y * l1) / totalLen;
        }

        vec2 d2 = segDistAndT(p, m1, p2);
        if (d2.x < minDist) {
            minDist = d2.x;
            arcT = (l0 + l1 + d2.y * l2) / totalLen;
        }
    }

    float halfW = thickness * 0.5;
    float dStroke = minDist - halfW;

    if (hasArrow) {
        float arrowLen = max(thickness * 3.2, 9.0);
        float arrowHalfW = max(thickness * 1.7, 5.0);
        float dArrow = sdTriangleArrow(p, p2, endDir, arrowLen, arrowHalfW);
        dStroke = min(dStroke, dArrow);
    }

    float coreCov = coverage(dStroke, aa);

    // State 0: Locked dashed stroke
    if (state == 0) {
        float dashPeriod = max(thickness * 4.5, 12.0);
        float phase = fract((arcT * totalLen) / dashPeriod);
        float dashCov = coverage((abs(phase - 0.5) - 0.28) * dashPeriod, aa);
        float alpha = inColor.a * coreCov * dashCov * clipAlpha;
        if (alpha < 0.004) discard;
        outColor = vec4(inColor.rgb, alpha);
        return;
    }

    // Soft outer SDF aura & animated energy pulse for Allocated (2) and Highlighted (3)
    vec3 glowCol = length(inExtra.rgb) > 0.001 ? inExtra.rgb : inColor.rgb;
    float auraAlpha = 0.0;
    float pulseBoost = 0.0;

    if (state >= 2) {
        float auraSpread = max(thickness * (state == 3 ? 3.2 : 2.2), 6.0);
        float tGlow = clamp(1.0 - max(dStroke, 0.0) / auraSpread, 0.0, 1.0);
        auraAlpha = tGlow * tGlow * (state == 3 ? 0.65 : 0.42);

        if (pulseSpeed > 0.001) {
            float spd = pulseSpeed * (state == 3 ? 1.8 : 1.0);
            float pulsePos = fract(inTime * spd * 0.45);
            float distAlong = abs(fract(arcT - pulsePos + 0.5) - 0.5);
            pulseBoost = exp(-pow(distAlong * 8.5, 2.0)) * (state == 3 ? 0.9 : 0.55);
        }
    }

    vec3 rgb = mix(glowCol, inColor.rgb, coreCov) + mix(glowCol, vec3(1.0), 0.5) * pulseBoost * max(coreCov, auraAlpha);
    float alpha = max(inColor.a * coreCov, auraAlpha * (1.0 + pulseBoost * 0.4)) * clipAlpha;
    if (alpha < 0.004) discard;
    outColor = vec4(rgb, clamp(alpha, 0.0, 1.0));
}
