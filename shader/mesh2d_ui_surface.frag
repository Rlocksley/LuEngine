#version 460
#extension GL_EXT_nonuniform_qualifier : require

// LuEngine 4-Shader Analytical SDF Suite (1/4): Core Surfaces, Bevels, Frames & Vector Icons.
// Paired with mesh2d_ui.vert. Registered twice:
//   - Pass 1 opaque crisp surfaces (alphaToCoverageEnable = true, depth write on)
//   - Pass 2 translucent glassmorphic panels & overlays (Z-sorted blending, depth write off)
//
// Uniform mapping (Component::Mesh2D):
//   color   fill color (linear RGBA). Multiplied with texture when textured.
//   uvRect  texture UV sub-rectangle (works simultaneously with border in `extra`!).
//   extra   border color (linear RGBA) independent of uvRect!
//   params:
//     x  corner radius / chamfer size in pixels
//     y  border width in pixels (or icon stroke width)
//     z  bevelStrength (1 px inner top specular rim catch, 0..1)
//     w  kind * 4.0 + gradient   (gradient in [-1, 1]: + raised bevel, - recessed inset)
//
// Shape kinds:
//   0      Rounded Rectangle (circle/pill when radius >= min(w, h) / 2)
//   1..15  Analytical SDF Vector Icons:
//            1 Check, 2 ChevronDown, 3 ChevronUp, 4 Cross, 5 ChevronRight, 6 ChevronLeft,
//            7 Plus, 8 Minus, 9 Search, 10 Lock, 11 Star, 12 Gear, 13 GripDots, 14 SortAsc, 15 SortDesc
//   16     Top-rounded rect      17 Bottom-rounded rect
//   18     Left-rounded rect     19 Right-rounded rect
//   20     Chamfered / Octagonal Frame (45 deg cut corners)
//   21     Regular Hexagon
//   22     Diamond / Rhombus
//   23     Notched Tactical Bracket (corner-only frame)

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

layout(set = 0, binding = 3) uniform sampler2D textureArray[];

float sdRoundBox(vec2 p, vec2 halfSize, vec4 r) {
    float rr = p.x < 0.0 ? (p.y < 0.0 ? r.x : r.w) : (p.y < 0.0 ? r.y : r.z);
    rr = min(rr, min(halfSize.x, halfSize.y));
    vec2 q = abs(p) - halfSize + vec2(rr);
    return min(max(q.x, q.y), 0.0) + length(max(q, vec2(0.0))) - rr;
}

float sdChamferBox(vec2 p, vec2 b, float c) {
    c = clamp(c, 0.0, min(b.x, b.y));
    vec2 q = abs(p) - b;
    float boxD = max(q.x, q.y);
    float diagD = (q.x + q.y + c) * 0.70710678;
    return max(boxD, diagD);
}

float sdHexagon(vec2 p, float r) {
    const vec3 k = vec3(-0.866025404, 0.5, 0.577350269);
    p = abs(p);
    p -= 2.0 * min(dot(k.xy, p), 0.0) * k.xy;
    p -= vec2(clamp(p.x, -k.z * r, k.z * r), r);
    return length(p) * sign(p.y);
}

float sdDiamond(vec2 p, vec2 b) {
    vec2 q = abs(p);
    float h = clamp((-2.0 * dot(q, b) + dot(b, b)) / max(dot(b, b), 1e-6), -1.0, 1.0);
    // Exact Manhattan / rhombus distance scaled to pixel space
    vec2 n = normalize(vec2(b.y, b.x));
    return dot(q, n) - b.x * b.y / max(length(b), 1e-5);
}

float sdSegment(vec2 p, vec2 a, vec2 b) {
    vec2 pa = p - a;
    vec2 ba = b - a;
    float h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
    return length(pa - ba * h);
}

float sdEquilateralTri(vec2 p, float r) {
    const float k = 1.732050808;
    p.x = abs(p.x) - r;
    p.y = p.y + r / k;
    if (p.x + k * p.y > 0.0) p = vec2(p.x - k * p.y, -k * p.x - p.y) * 0.5;
    p.x -= clamp(p.x, -2.0 * r, 0.0);
    return -length(p) * sign(p.y);
}

float sdStar5(vec2 p, float r, float rf) {
    const vec2 k1 = vec2(0.809016994, -0.587785252);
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

float sdIcon(int kind, vec2 p, float s) {
    if (kind == 1) { // Check
        return min(sdSegment(p, vec2(-0.28, 0.02) * s, vec2(-0.08, 0.24) * s),
                   sdSegment(p, vec2(-0.08, 0.24) * s, vec2(0.30, -0.22) * s));
    }
    if (kind == 2 || kind == 3) { // ChevronDown / ChevronUp
        float f = (kind == 2) ? 1.0 : -1.0;
        return min(sdSegment(p, vec2(-0.30, -0.12 * f) * s, vec2(0.0, 0.16 * f) * s),
                   sdSegment(p, vec2(0.0, 0.16 * f) * s, vec2(0.30, -0.12 * f) * s));
    }
    if (kind == 4) { // Cross
        return min(sdSegment(p, vec2(-0.24, -0.24) * s, vec2(0.24, 0.24) * s),
                   sdSegment(p, vec2(0.24, -0.24) * s, vec2(-0.24, 0.24) * s));
    }
    if (kind == 5 || kind == 6) { // ChevronRight / ChevronLeft
        float f = (kind == 5) ? 1.0 : -1.0;
        return min(sdSegment(p, vec2(-0.12 * f, -0.30) * s, vec2(0.16 * f, 0.0) * s),
                   sdSegment(p, vec2(0.16 * f, 0.0) * s, vec2(-0.12 * f, 0.30) * s));
    }
    if (kind == 7) { // Plus
        return min(sdSegment(p, vec2(-0.28, 0.0) * s, vec2(0.28, 0.0) * s),
                   sdSegment(p, vec2(0.0, -0.28) * s, vec2(0.0, 0.28) * s));
    }
    if (kind == 8) { // Minus
        return sdSegment(p, vec2(-0.28, 0.0) * s, vec2(0.28, 0.0) * s);
    }
    if (kind == 9) { // Search (magnifying glass)
        float ring = abs(length(p - vec2(-0.07, -0.07) * s) - 0.20 * s);
        float handle = sdSegment(p, vec2(0.08, 0.08) * s, vec2(0.30, 0.30) * s);
        return min(ring, handle);
    }
    if (kind == 10) { // Lock
        float body = sdRoundBox(p - vec2(0.0, 0.12 * s), vec2(0.24, 0.19) * s, vec4(0.04 * s));
        vec2 sp = p - vec2(0.0, -0.08 * s);
        float arc = abs(length(vec2(sp.x, min(sp.y, 0.0))) - 0.14 * s);
        float legs = min(sdSegment(p, vec2(-0.14, -0.08) * s, vec2(-0.14, 0.0) * s),
                         sdSegment(p, vec2(0.14, -0.08) * s, vec2(0.14, 0.0) * s));
        return min(body, min(arc, legs));
    }
    if (kind == 11) { // Star (filled)
        return sdStar5(vec2(p.x, -p.y), 0.34 * s, 0.45);
    }
    if (kind == 12) { // Gear
        float a = atan(p.y, p.x);
        float tooth = 0.055 * s * smoothstep(-0.3, 0.3, cos(a * 8.0));
        float outer = length(p) - (0.25 * s + tooth);
        float hole = 0.10 * s - length(p);
        return max(outer, hole);
    }
    if (kind == 13) { // GripDots (3x2 dots)
        float d = 1e6;
        for (int gx = -1; gx <= 1; ++gx) {
            for (int gy = -1; gy <= 1; ++gy) {
                if (gy == 0) continue;
                vec2 c = vec2(float(gx) * 0.20, float(gy) * 0.13) * s;
                d = min(d, length(p - c) - 0.055 * s);
            }
        }
        return d;
    }
    if (kind == 14) { // SortAsc (up triangle)
        return sdEquilateralTri(vec2(p.x, -p.y + 0.05 * s), 0.24 * s);
    }
    // 15: SortDesc (down triangle)
    return sdEquilateralTri(vec2(p.x, p.y + 0.05 * s), 0.24 * s);
}

float sdShape(int kind, vec2 p, vec2 halfSize, float radius) {
    if (kind == 20) {
        return sdChamferBox(p, halfSize, radius);
    }
    if (kind == 21) {
        return sdHexagon(p, min(halfSize.x, halfSize.y));
    }
    if (kind == 22) {
        return sdDiamond(p, halfSize);
    }
    vec4 radii = vec4(radius);
    if (kind == 16) radii = vec4(radius, radius, 0.0, 0.0);
    else if (kind == 17) radii = vec4(0.0, 0.0, radius, radius);
    else if (kind == 18) radii = vec4(radius, 0.0, 0.0, radius);
    else if (kind == 19) radii = vec4(0.0, radius, radius, 0.0);
    return sdRoundBox(p, halfSize, radii);
}

float coverage(float d, float aa) {
    return clamp(0.5 - d / aa, 0.0, 1.0);
}

float noise(vec2 fragCoord) {
    return fract(52.9829189 * fract(dot(fragCoord, vec2(0.06711056, 0.00583715))));
}

vec3 ditherLinear(vec3 linearColor, float n) {
    vec3 s = pow(max(linearColor, vec3(0.0)), vec3(1.0 / 2.2));
    s += vec3((n - 0.5) / 255.0);
    return pow(max(s, vec3(0.0)), vec3(2.2));
}

void main() {
    float wParam = inParams.w;
    int kind = int(floor((wParam + 2.0) / 4.0));
    float gradient = wParam - 4.0 * float(kind);
    float radius = inParams.x;
    float bw = inParams.y;
    float bevelStrength = clamp(inParams.z, 0.0, 1.0);

    vec2 p = (inLocal - vec2(0.5)) * inSize;
    float aa = max(max(length(dFdx(p)), length(dFdy(p))), 1e-4);
    float n = noise(gl_FragCoord.xy);

    vec4 tex = vec4(1.0);
    if (inTextureId != 0xFFFFFFFFu) {
        tex = texture(textureArray[nonuniformEXT(inTextureId)], inUv);
    }

    // Border comes from Mesh2D::extra (works simultaneously with textured uvRect!)
    // Falls back to legacy inBorder only when untextured and extra is zero.
    vec4 border = inExtra;
    if (border.a <= 1e-5 && inTextureId == 0xFFFFFFFFu && inBorder.a > 1e-5 && inBorder != vec4(0.0, 0.0, 1.0, 1.0)) {
        border = inBorder;
    }

    // Clipping (anti-aliased screen-pixel edge)
    vec2 fw = max(fwidth(inClip), vec2(1e-6));
    vec2 insideClip = min(inClip, vec2(1.0) - inClip) / fw;
    float clipAlpha = clamp(min(insideClip.x, insideClip.y) + 0.5, 0.0, 1.0);

    float shade = 1.0 + gradient * (1.0 - 2.0 * clamp(inLocal.y, 0.0, 1.0));
    vec4 fill = vec4(inColor.rgb * tex.rgb * shade, inColor.a * tex.a);

    // 1..15: Analytical SDF Vector Icons
    if (kind >= 1 && kind <= 15) {
        float s = min(inSize.x, inSize.y);
        float d = sdIcon(kind, p, s);
        bool filledIcon = (kind == 10 || kind == 11 || kind == 12 || kind == 13 || kind == 14 || kind == 15);
        if (!filledIcon) d -= max(bw, 1.5) * 0.5;
        float a = fill.a * coverage(d, aa) * clipAlpha;
        if (a < 0.004) discard;
        outColor = vec4(ditherLinear(fill.rgb, n), a);
        return;
    }

    vec2 halfSize = inSize * 0.5;

    // 23: Notched Tactical Bracket (corner-only frame + optional fill)
    if (kind == 23) {
        float d = sdRoundBox(p, halfSize, vec4(min(radius, 4.0)));
        float outer = coverage(d, aa);
        float inner = bw > 0.0 ? coverage(d + bw, aa) : outer;
        float cornerLen = clamp(min(inSize.x, inSize.y) * 0.26, 6.0, 22.0);
        vec2 edgeDist = halfSize - abs(p);
        float cornerMask = step(min(edgeDist.x, edgeDist.y), cornerLen);
        float bracketStroke = (1.0 - inner) * cornerMask;
        float ba = border.a * bracketStroke;
        float fa = fill.a * inner;
        float ca = ba + fa * (1.0 - ba);
        vec3 rgb = ca > 1e-5 ? (border.rgb * ba + fill.rgb * fa * (1.0 - ba)) / ca : vec3(0.0);
        float a = ca * outer * clipAlpha;
        if (a < 0.004) discard;
        outColor = vec4(ditherLinear(rgb, n), a);
        return;
    }

    float d = sdShape(kind, p, halfSize, radius);
    float outer = coverage(d, aa);
    float inner = bw > 0.0 ? coverage(d + bw, aa) : outer;

    // 1 px inner top specular bevel rim & recessed inner shadow
    if (bevelStrength > 0.001 && inner > 0.01) {
        float dInner = d + bw;
        float rimBand = smoothstep(-2.5, -0.3, dInner) * smoothstep(0.4, -0.3, dInner);
        float topFactor = clamp(1.0 - inLocal.y * 2.2, 0.0, 1.0);
        if (gradient >= 0.0) {
            fill.rgb += vec3(bevelStrength * 0.35 * rimBand * topFactor);
        } else {
            // Recessed / inset inner shadow at top edge
            float shadowBand = smoothstep(-5.0, 0.0, dInner) * topFactor;
            fill.rgb *= mix(1.0, 1.0 - bevelStrength * 0.55, shadowBand);
        }
    }

    float fa = fill.a;
    float ba = border.a;
    float ca = ba + (fa - ba) * inner;
    vec3 cp = border.rgb * ba * (1.0 - inner) + fill.rgb * fa * inner;
    vec3 rgb = ca > 1e-5 ? cp / ca : vec3(0.0);

    float alpha = ca * outer * clipAlpha;
    if (alpha < 0.004) discard;
    outColor = vec4(ditherLinear(rgb, n), alpha);
}
