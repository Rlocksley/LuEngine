#version 460

// LuEngine 4-Shader Analytical SDF Suite (4/4): Analytical SDF Graph Connectors & Splines.
// Paired with mesh2d_ui.vert. Registered in Pass 2 (TransparentGraphics2DPipelineConfig).
//
// Each edge renders inside a tight bounding quad spanning [from, to] (+ bend control + glow margin).
// Normalized local endpoints in [0..1] quad space are passed via Mesh2D::uvRect and Mesh2D::extra:
//   color   core line color (linear RGBA)
//   uvRect  (fromLocal.x, fromLocal.y, toLocal.x, toLocal.y) in 0..1 quad coordinates
//   params:
//     x  thickness in pixels
//     y  curveType: 0 = Straight, 1 = QuadraticBezier, 2 = OrthogonalH, 3 = OrthogonalV
//     z  pulseSpeed (> 0 enables animated energy pulse along curve parameter t via camera.time)
//     w  flags bitmask: bit 0 = dashed (locked), bit 1 = arrowHead, bit 2 = outerGlow
//   extra:
//     x  ctrlLocal.x (QuadraticBezier control point in 0..1 quad space)
//     y  ctrlLocal.y
//     z  glowWidth in pixels
//     w  glowAlpha (0..1)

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

// Returns vec2(distance, parameter t in [0..1])
vec2 sdSegmentT(vec2 p, vec2 a, vec2 b) {
    vec2 pa = p - a;
    vec2 ba = b - a;
    float t = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
    return vec2(length(pa - ba * t), t);
}

// Fast 16-segment piecewise analytical approximation of quadratic Bezier distance + curve parameter t
vec2 sdQuadBezierT(vec2 p, vec2 a, vec2 b, vec2 c) {
    float bestD = 1e9;
    float bestT = 0.0;
    vec2 prev = a;
    const int STEPS = 16;
    for (int i = 1; i <= STEPS; ++i) {
        float t1 = float(i) / float(STEPS);
        float u = 1.0 - t1;
        vec2 cur = u * u * a + 2.0 * u * t1 * b + t1 * t1 * c;
        vec2 st = sdSegmentT(p, prev, cur);
        if (st.x < bestD) {
            bestD = st.x;
            float t0 = float(i - 1) / float(STEPS);
            bestT = mix(t0, t1, st.y);
        }
        prev = cur;
    }
    return vec2(bestD, bestT);
}

vec2 sdOrthogonalT(vec2 p, vec2 a, vec2 b, bool horizFirst) {
    vec2 mid1, mid2;
    if (horizFirst) {
        float mx = 0.5 * (a.x + b.x);
        mid1 = vec2(mx, a.y);
        mid2 = vec2(mx, b.y);
    } else {
        float my = 0.5 * (a.y + b.y);
        mid1 = vec2(a.x, my);
        mid2 = vec2(b.x, my);
    }

    float l1 = length(mid1 - a);
    float l2 = length(mid2 - mid1);
    float l3 = length(b - mid2);
    float total = max(l1 + l2 + l3, 1e-5);

    vec2 s1 = sdSegmentT(p, a, mid1);
    vec2 s2 = sdSegmentT(p, mid1, mid2);
    vec2 s3 = sdSegmentT(p, mid2, b);

    float d = s1.x;
    float t = (s1.y * l1) / total;
    if (s2.x < d) { d = s2.x; t = (l1 + s2.y * l2) / total; }
    if (s3.x < d) { d = s3.x; t = (l1 + l2 + s3.y * l3) / total; }
    return vec2(d, t);
}

void main() {
    vec2 fw = max(fwidth(inClip), vec2(1e-6));
    vec2 insideClip = min(inClip, vec2(1.0) - inClip) / fw;
    float clipAlpha = clamp(min(insideClip.x, insideClip.y) + 0.5, 0.0, 1.0);

    vec2 p = inLocal * inSize;
    vec2 a = inBorder.xy * inSize;
    vec2 b = inBorder.zw * inSize;
    vec2 ctrl = inExtra.xy * inSize;

    float thickness = max(inParams.x, 1.0);
    int curveType = int(floor(inParams.y + 0.5));
    float pulseSpeed = inParams.z;
    int flags = int(floor(inParams.w + 0.5));
    bool dashed = (flags & 1) != 0;
    bool arrowHead = (flags & 2) != 0;
    bool hasGlow = (flags & 4) != 0;

    float aa = max(max(length(dFdx(p)), length(dFdy(p))), 1e-4);

    vec2 dt;
    vec2 endDir;
    if (curveType == 1) {
        dt = sdQuadBezierT(p, a, ctrl, b);
        endDir = normalize(b - ctrl + vec2(1e-5, 0.0));
    } else if (curveType == 2) {
        dt = sdOrthogonalT(p, a, b, true);
        endDir = normalize(vec2(b.x - a.x, 0.0) + vec2(1e-5, 0.0));
    } else if (curveType == 3) {
        dt = sdOrthogonalT(p, a, b, false);
        endDir = normalize(vec2(0.0, b.y - a.y) + vec2(0.0, 1e-5));
    } else {
        dt = sdSegmentT(p, a, b);
        endDir = normalize(b - a + vec2(1e-5, 0.0));
    }

    float d = dt.x - thickness * 0.5;
    float t = dt.y;

    // Optional directional arrowhead near endpoint b
    if (arrowHead) {
        float arrowLen = max(thickness * 3.2, 9.0);
        vec2 perp = vec2(-endDir.y, endDir.x);
        vec2 tip = b;
        vec2 leftWing = b - endDir * arrowLen + perp * (arrowLen * 0.55);
        vec2 rightWing = b - endDir * arrowLen - perp * (arrowLen * 0.55);
        float da = min(sdSegmentT(p, tip, leftWing).x, sdSegmentT(p, tip, rightWing).x) - thickness * 0.45;
        d = min(d, da);
    }

    float coreMask = clamp(0.5 - d / aa, 0.0, 1.0);

    // Optional SDF dashed pattern for locked edges
    if (dashed) {
        float approxLen = max(length(b - a), 1.0);
        float dashPhase = fract((t * approxLen) / 14.0);
        float dashMask = smoothstep(0.0, 0.08, dashPhase) * (1.0 - smoothstep(0.52, 0.60, dashPhase));
        coreMask *= dashMask;
    }

    // Animated energy pulse traveling along t
    float pulseBoost = 0.0;
    if (pulseSpeed > 0.001) {
        float head = fract(camera.time * pulseSpeed);
        float delta = abs(t - head);
        delta = min(delta, 1.0 - delta);
        pulseBoost = exp(-delta * 16.0);
    }

    // Soft outer SDF aura
    float glowAlpha = 0.0;
    if (hasGlow && inExtra.z > 0.5) {
        float gw = inExtra.z;
        float gt = clamp(1.0 - max(d, 0.0) / gw, 0.0, 1.0);
        glowAlpha = gt * gt * inExtra.w * (0.75 + 0.5 * pulseBoost);
    }

    vec3 rgb = inColor.rgb * (1.0 + 0.85 * pulseBoost);
    float alpha = clamp(inColor.a * coreMask + glowAlpha, 0.0, 1.0) * clipAlpha;
    if (alpha < 0.004) discard;
    outColor = vec4(rgb, alpha);
}
