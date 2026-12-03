#version 460
#extension GL_EXT_nonuniform_qualifier : require

// AAA UI Surface Shader (pair of mesh2d_ui.vert).
// Used in BOTH Pass 1 (opaque + alphaToCoverageEnable = true) and Pass 2 (transparent glass panels).
//
// Component::Mesh2D mapping:
//   color   fill RGBA (linear). For textured shapes, multiplied as tint.
//   uvRect  when textured: sub-rectangle UV. When untextured & extra.a == 0: legacy border RGBA.
//   extra   when extra.a > 0: border RGBA (allows textured icons + colored SDF rarity border in 1 draw!).
//   params  x = corner radius / chamfer size in pixels (or grid spacing for kind == 24)
//           y = border width in pixels (or icon stroke width)
//           z = inner specular bevel strength (0..1; 0 = flat, ~0.18 = crisp machined top highlight)
//           w = kind * 4.0 + gradient, gradient in [-1.5 .. 1.5] (+ = raised, - = recessed inset shadow)
//
// Shape kinds:
//   0  rounded rectangle (circle/pill when radius >= min(w,h)/2)
//   1  check mark        2  chevron down    3  chevron up       4  cross (X)
//   5  chevron right     6  chevron left    7  top-rounded rect 8  bottom-rounded rect
//   9  plus (+)          10 minus (-)       11 search magnifier 12 lock
//   13 five-point star   14 gear / cog      15 resize grip dots 16 sort ascending
//   17 sort descending   18 left-rounded    19 right-rounded
//   20 chamfered octagon 21 regular hexagon 22 diamond          23 notched tactical bracket
//   24 analytical SDF canvas grid backdrop (params.x = spacing px, params.y = line thickness px)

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
    float dBox = max(q.x, q.y);
    float dDiag = (abs(p.x) + abs(p.y) - (b.x + b.y - c)) * 0.70710678;
    return max(dBox, dDiag);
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

float sdSegment(vec2 p, vec2 a, vec2 b) {
    vec2 pa = p - a;
    vec2 ba = b - a;
    float denom = max(dot(ba, ba), 1e-6);
    float h = clamp(dot(pa, ba) / denom, 0.0, 1.0);
    return length(pa - ba * h);
}

float sdTriangleIsosceles(vec2 p, vec2 q) {
    p.x = abs(p.x);
    vec2 a = p - q * clamp(dot(p, q) / dot(q, q), 0.0, 1.0);
    vec2 b = p - q * vec2(clamp(p.x / q.x, 0.0, 1.0), 1.0);
    float k = sign(q.y);
    float d = min(dot(a, a), dot(b, b));
    float s = max(k * (p.x * q.y - p.y * q.x), k * (p.y - q.y));
    return sqrt(d) * sign(s);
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

float coverage(float d, float aa) {
    return clamp(0.5 - d / aa, 0.0, 1.0);
}

float noise(vec2 fragCoord) {
    return fract(52.9829189 * fract(dot(fragCoord, vec2(0.06711056, 0.00583715))));
}

vec3 ditherLinear(vec3 linearColor, float n) {
    vec3 s = pow(max(linearColor, vec3(0.0)), vec3(1.0 / 2.2));
    s = s + vec3((n - 0.5) / 255.0);
    return pow(max(s, vec3(0.0)), vec3(2.2));
}

float sdIcon(int kind, vec2 p, float s, float bw) {
    float halfStroke = max(bw * 0.5, 0.75);
    if (kind == 1) { // check mark
        return min(sdSegment(p, vec2(-0.28, 0.02) * s, vec2(-0.08, 0.24) * s),
                   sdSegment(p, vec2(-0.08, 0.24) * s, vec2(0.30, -0.22) * s)) - halfStroke;
    }
    if (kind == 2 || kind == 3) { // chevron down / up
        float f = kind == 2 ? 1.0 : -1.0;
        return min(sdSegment(p, vec2(-0.28, -0.12 * f) * s, vec2(0.0, 0.16 * f) * s),
                   sdSegment(p, vec2(0.0, 0.16 * f) * s, vec2(0.28, -0.12 * f) * s)) - halfStroke;
    }
    if (kind == 4) { // cross
        return min(sdSegment(p, vec2(-0.24, -0.24) * s, vec2(0.24, 0.24) * s),
                   sdSegment(p, vec2(0.24, -0.24) * s, vec2(-0.24, 0.24) * s)) - halfStroke;
    }
    if (kind == 5 || kind == 6) { // chevron right / left
        float f = kind == 5 ? 1.0 : -1.0;
        return min(sdSegment(p, vec2(-0.12 * f, -0.28) * s, vec2(0.16 * f, 0.0) * s),
                   sdSegment(p, vec2(0.16 * f, 0.0) * s, vec2(-0.12 * f, 0.28) * s)) - halfStroke;
    }
    if (kind == 9) { // plus
        return min(sdSegment(p, vec2(-0.26, 0.0) * s, vec2(0.26, 0.0) * s),
                   sdSegment(p, vec2(0.0, -0.26) * s, vec2(0.0, 0.26) * s)) - halfStroke;
    }
    if (kind == 10) { // minus
        return sdSegment(p, vec2(-0.26, 0.0) * s, vec2(0.26, 0.0) * s) - halfStroke;
    }
    if (kind == 11) { // search magnifier
        float ring = abs(length(p - vec2(-0.07, -0.07) * s) - 0.21 * s) - halfStroke;
        float handle = sdSegment(p, vec2(0.08, 0.08) * s, vec2(0.30, 0.30) * s) - halfStroke;
        return min(ring, handle);
    }
    if (kind == 12) { // lock
        float body = sdRoundBox(p - vec2(0.0, 0.11) * s, vec2(0.24, 0.19) * s, vec4(0.05 * s));
        vec2 sp = p - vec2(0.0, -0.09) * s;
        float shackle = abs(length(vec2(sp.x, min(sp.y, 0.0))) - 0.15 * s) - halfStroke;
        shackle = max(shackle, sp.y - 0.06 * s);
        return min(body, shackle);
    }
    if (kind == 13) { // 5-point star (flip y so top point faces up)
        return sdStar5(vec2(p.x, -p.y), 0.36 * s, 0.45);
    }
    if (kind == 14) { // gear / cog
        float r = length(p);
        float a = atan(p.y, p.x);
        float teeth = 0.055 * s * clamp(cos(a * 8.0) * 3.0, -1.0, 1.0);
        float outer = r - (0.30 * s + teeth);
        float hole = 0.13 * s - r;
        return max(outer, hole);
    }
    if (kind == 15) { // resize grip dots (3 diagonal rows in bottom-right)
        float rDot = max(0.065 * s, 1.1);
        float d = 1e6;
        d = min(d, length(p - vec2(0.22, 0.22) * s) - rDot);
        d = min(d, length(p - vec2(0.00, 0.22) * s) - rDot);
        d = min(d, length(p - vec2(0.22, 0.00) * s) - rDot);
        d = min(d, length(p - vec2(-0.22, 0.22) * s) - rDot);
        d = min(d, length(p - vec2(0.00, 0.00) * s) - rDot);
        d = min(d, length(p - vec2(0.22, -0.22) * s) - rDot);
        return d;
    }
    if (kind == 16 || kind == 17) { // sort asc / desc filled triangle
        vec2 tp = kind == 16 ? vec2(p.x, p.y + 0.14 * s) : vec2(p.x, -p.y + 0.14 * s);
        return sdTriangleIsosceles(tp, vec2(0.26 * s, 0.28 * s)) - 0.02 * s;
    }
    return 1e6;
}

float evalShapeSDF(int kind, vec2 p, vec2 halfSize, float radius) {
    if (kind == 20) return sdChamferBox(p, halfSize, radius);
    if (kind == 21) return sdHexagon(p, min(halfSize.x, halfSize.y), radius);
    if (kind == 22) return sdDiamond(p, halfSize, radius);

    vec4 radii = vec4(radius);
    if (kind == 7)  radii = vec4(radius, radius, 0.0, 0.0);
    if (kind == 8)  radii = vec4(0.0, 0.0, radius, radius);
    if (kind == 18) radii = vec4(radius, 0.0, 0.0, radius);
    if (kind == 19) radii = vec4(0.0, radius, radius, 0.0);
    return sdRoundBox(p, halfSize, radii);
}

void main() {
    vec2 p = (inLocal - vec2(0.5)) * inSize;
    float aa = max(max(length(dFdx(p)), length(dFdy(p))), 1e-4);

    float wParam = inParams.w;
    int kind = int(floor((wParam + 2.0) / 4.0));
    float gradient = wParam - 4.0 * float(kind);
    float radius = inParams.x;
    float bw = inParams.y;
    float bevel = clamp(inParams.z, 0.0, 1.0);
    float n = noise(gl_FragCoord.xy);

    // Clip rectangle (anti-aliased screen pixels)
    vec2 fw = max(fwidth(inClip), vec2(1e-6));
    vec2 insideClip = min(inClip, vec2(1.0) - inClip) / fw;
    float clipAlpha = clamp(min(insideClip.x, insideClip.y) + 0.5, 0.0, 1.0);

    // Special kind 24: analytical SDF canvas background grid (UICanvas)
    if (kind == 24) {
        float spacing = max(radius, 8.0);
        float lineW = max(bw, 1.0);
        vec2 worldPx = inLocal * inSize + inExtra.xy; // extra.xy carries pan offset in canvas pixels
        vec2 gMinor = abs(fract(worldPx / spacing - 0.5) - 0.5) * spacing;
        float dMinor = min(gMinor.x, gMinor.y) - lineW * 0.5;
        vec2 gMajor = abs(fract(worldPx / (spacing * 4.0) - 0.5) - 0.5) * (spacing * 4.0);
        float dMajor = min(gMajor.x, gMajor.y) - lineW * 0.85;

        float minorCov = coverage(dMinor, aa) * 0.35;
        float majorCov = coverage(dMajor, aa) * 0.75;
        float gridAlpha = max(minorCov, majorCov);
        vec3 baseRgb = inColor.rgb;
        vec3 lineRgb = inBorder.a > 0.001 ? inBorder.rgb : vec3(0.35, 0.45, 0.58);
        vec3 rgb = mix(baseRgb, lineRgb, gridAlpha * (inBorder.a > 0.001 ? inBorder.a : 0.25));
        float outA = max(inColor.a, gridAlpha * inBorder.a) * clipAlpha;
        if (outA < 0.004) discard;
        outColor = vec4(ditherLinear(rgb, n), outA);
        return;
    }

    vec4 tex = vec4(1.0);
    vec4 border = inExtra.a > 0.001 ? inExtra : inBorder;
    if (inTextureId != 0xFFFFFFFFu) {
        tex = texture(textureArray[nonuniformEXT(inTextureId)], inUv);
        if (inExtra.a <= 0.001) {
            border = vec4(0.0); // uvRect is UVs; border comes from extra when set
        }
    }

    float shade = 1.0 + gradient * (1.0 - 2.0 * clamp(inLocal.y, 0.0, 1.0));
    vec4 fill = vec4(inColor.rgb * tex.rgb * shade, inColor.a * tex.a);

    // Analytical vector icons (kinds 1..6 and 9..17)
    bool isIcon = (kind >= 1 && kind <= 6) || (kind >= 9 && kind <= 17);
    if (isIcon) {
        float d = sdIcon(kind, p, min(inSize.x, inSize.y), bw);
        float alpha = fill.a * coverage(d, aa) * clipAlpha;
        if (alpha < 0.004) discard;
        outColor = vec4(ditherLinear(fill.rgb, n), alpha);
        return;
    }

    vec2 halfSize = inSize * 0.5;

    // Kind 23: Notched tactical corner brackets + subtle fill
    if (kind == 23) {
        float d = sdRoundBox(p, halfSize, vec4(min(radius, 4.0)));
        float outer = coverage(d, aa);
        float inner = bw > 0.0 ? coverage(d + bw, aa) : outer;
        float cornerLen = max(radius * 2.5, min(inSize.x, inSize.y) * 0.22);
        vec2 edgeDist = halfSize - abs(p);
        float inCorner = (edgeDist.x < cornerLen || edgeDist.y < cornerLen) ? 1.0 : 0.0;
        float borderMask = (1.0 - inner) * inCorner;
        float fa = fill.a;
        float ba = border.a * borderMask;
        float ca = ba + fa * (1.0 - borderMask);
        vec3 rgb = mix(fill.rgb, border.rgb, borderMask * border.a);
        float alpha = ca * outer * clipAlpha;
        if (alpha < 0.004) discard;
        outColor = vec4(ditherLinear(rgb, n), alpha);
        return;
    }

    float d = evalShapeSDF(kind, p, halfSize, radius);
    float outer = coverage(d, aa);
    float inner = bw > 0.0 ? coverage(d + bw, aa) : outer;

    // Tactile inner specular top bevel highlight + recessed inner shadow
    if (bevel > 0.001 && inner > 0.001) {
        float innerDist = -(d + bw); // > 0 inside body
        vec2 grad = vec2(dFdx(d), dFdy(d));
        float gLen = length(grad);
        vec2 normal2D = gLen > 1e-5 ? grad / gLen : vec2(0.0, -1.0);
        float rimBand = exp(-max(innerDist, 0.0) * 0.75);
        float topHighlight = max(-normal2D.y, 0.0) * rimBand * bevel;
        float bottomShade = max(normal2D.y, 0.0) * rimBand * bevel * 0.45;
        fill.rgb = fill.rgb * (1.0 - bottomShade) + vec3(topHighlight * 0.35);
    }

    if (gradient < -0.02 && inner > 0.001) {
        float innerDist = max(-(d + bw), 0.0);
        float insetShadow = exp(-innerDist * 0.22) * clamp(-gradient * 1.4, 0.0, 0.45);
        fill.rgb *= (1.0 - insetShadow);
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
