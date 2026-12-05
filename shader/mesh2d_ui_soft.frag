#version 460

// LuEngine 4-Shader Analytical SDF Suite (2/4): Soft Elevation Shadows, Blooms & Animated Halos.
// Paired with mesh2d_ui.vert. Registered in Pass 2 (TransparentGraphics2DPipelineConfig, cullMode = NONE).
//
// Uniform mapping (Component::Mesh2D):
//   color   glow / shadow color (linear RGBA)
//   params:
//     x  corner radius / chamfer size in pixels (or pan.x when kind == 24)
//     y  margin in pixels (how much smaller the caster is than the quad) (or pan.y when kind == 24)
//     z  softness (blur radius in pixels) (or zoom when kind == 24)
//     w  shapeKind * 4.0   (0=RoundRect, 20=Chamfer, 21=Hex, 22=Diamond, 24=ProceduralCanvasGrid)
//   extra:
//     x  pulseSpeed (> 0 enables camera.time sinusoidal breathing pulse) (or gridSpacing when kind == 24)
//     y  shadowOffsetY (directional Y shift in pixels, e.g. +3.0 for drop shadows) (or majorEvery when kind == 24)
//     z  pulseMin (minimum pulse multiplier, default 0.55 when 0) (or gridStyle: 0=Cartesian, 1=Dotted, 2=Constellation)
//     w  unused (or originAxesAlpha when kind == 24)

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

    // Kind 24: Procedural Anti-Aliased Pan/Zoom Canvas Grid / Constellation Backdrop
    if (kind == 24) {
        vec2 pan = inParams.xy;
        float zoom = max(inParams.z, 1e-4);
        float spacing = max(inExtra.x, 8.0);
        float majorEvery = max(inExtra.y, 2.0);
        int gridStyle = int(floor(inExtra.z + 0.5));
        float axesAlpha = clamp(inExtra.w, 0.0, 1.0);

        vec2 screenP = inLocal * inSize;
        vec2 canvasP = (screenP - pan) / zoom;

        // Screen-space pixel width in canvas units
        float pxInCanvas = 1.0 / zoom;
        float minorAlphaFade = smoothstep(8.0, 22.0, spacing * zoom);

        float gridMask = 0.0;
        if (gridStyle == 1) {
            // Dotted grid (crisp SDF dots at intersections)
            vec2 cell = canvasP / spacing;
            vec2 distMinor = abs(fract(cell + 0.5) - 0.5) * spacing * zoom;
            float dotMinor = 1.0 - smoothstep(0.9, 1.8, length(distMinor));

            float majorSpacing = spacing * majorEvery;
            vec2 cellMaj = canvasP / majorSpacing;
            vec2 distMajor = abs(fract(cellMaj + 0.5) - 0.5) * majorSpacing * zoom;
            float dotMajor = 1.0 - smoothstep(1.6, 2.6, length(distMajor));

            gridMask = max(dotMinor * 0.45 * minorAlphaFade, dotMajor * 0.95);
        } else {
            // Cartesian minor + major grid lines
            vec2 distMinor = abs(fract(canvasP / spacing + 0.5) - 0.5) * spacing * zoom;
            float lineMinor = 1.0 - smoothstep(0.45, 1.25, min(distMinor.x, distMinor.y));

            float majorSpacing = spacing * majorEvery;
            vec2 distMajor = abs(fract(canvasP / majorSpacing + 0.5) - 0.5) * majorSpacing * zoom;
            float lineMajor = 1.0 - smoothstep(0.65, 1.55, min(distMajor.x, distMajor.y));

            gridMask = max(lineMinor * 0.35 * minorAlphaFade, lineMajor * 0.85);

            if (gridStyle == 2) {
                // Constellation: add subtle concentric radial rings around canvas origin (0,0)
                float r = length(canvasP);
                float ringStep = majorSpacing * 1.25;
                float ringDist = abs(fract(r / ringStep + 0.5) - 0.5) * ringStep * zoom;
                float ringLine = (1.0 - smoothstep(0.65, 1.65, ringDist)) * smoothstep(20.0, 60.0, r * zoom);
                gridMask = max(gridMask * 0.65, ringLine * 0.95);
            }
        }

        // Subtle origin axes crosshairs (X=0, Y=0)
        float axisMask = 0.0;
        if (axesAlpha > 0.001) {
            vec2 axisDist = abs(canvasP) * zoom;
            axisMask = (1.0 - smoothstep(0.75, 1.75, min(axisDist.x, axisDist.y))) * axesAlpha;
        }

        float combined = clamp(max(gridMask * inColor.a, axisMask), 0.0, 1.0) * clipAlpha;
        if (combined < 0.004) discard;
        outColor = vec4(inColor.rgb, combined);
        return;
    }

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
