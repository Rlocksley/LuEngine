#ifndef ATMOSPHERE_COMMON_GLSL
#define ATMOSPHERE_COMMON_GLSL

// =============================================================================
// LuEngine AAA Atmosphere Common (Phase 3)
// Shared Rayleigh + Mie sky scattering, limb-darkened Sun disc, animated
// multi-layer procedural clouds, hemisphere ambient fill, and unified aerial
// perspective / horizon fog across Sky, Terrain, Foliage, Grass & Props.
// =============================================================================

float atmoHash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float atmoNoise2(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = atmoHash21(i);
    float b = atmoHash21(i + vec2(1.0, 0.0));
    float c = atmoHash21(i + vec2(0.0, 1.0));
    float d = atmoHash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float atmoFbm(vec2 p) {
    float v = 0.0;
    float a = 0.5;
    mat2 rot = mat2(0.80, -0.60, 0.60, 0.80);
    for (int i = 0; i < 5; ++i) {
        v += a * atmoNoise2(p);
        p = rot * p * 2.04 + vec2(13.7, 7.3);
        a *= 0.5;
    }
    return v;
}

float atmoHenyeyGreenstein(float cosTheta, float g) {
    float g2 = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 1e-3);
    return (1.0 - g2) / (4.0 * 3.14159265 * pow(denom, 1.5));
}

// Physically inspired Rayleigh + Mie sky radiance along view direction `rayDir`
vec3 evaluateSkyScattering(vec3 rayDir, vec3 sunDir, vec3 sunColor) {
    float sunElev = clamp(sunDir.y, -0.25, 1.0);
    float dayFactor    = smoothstep(-0.08, 0.22, sunElev);
    float goldenFactor = smoothstep(-0.08, 0.08, sunElev) * (1.0 - smoothstep(0.14, 0.48, sunElev));
    float nightFactor  = 1.0 - dayFactor;

    // Zenith & horizon palettes dynamically driven by solar elevation
    vec3 dayZenith     = vec3(0.11, 0.28, 0.64);
    vec3 dayHorizon    = vec3(0.56, 0.74, 0.90);
    vec3 goldenZenith  = vec3(0.14, 0.24, 0.52);
    vec3 goldenHorizon = vec3(0.98, 0.62, 0.34);
    vec3 nightZenith   = vec3(0.015, 0.025, 0.06);
    vec3 nightHorizon  = vec3(0.05, 0.07, 0.13);

    vec3 zenithCol  = mix(nightZenith,  mix(dayZenith,  goldenZenith,  goldenFactor), dayFactor);
    vec3 horizonCol = mix(nightHorizon, mix(dayHorizon, goldenHorizon, goldenFactor), dayFactor);

    float elev = max(rayDir.y, 0.0);
    // Rayleigh optical depth curve: crisp horizon band transitioning smoothly to zenith
    float rayleighT = pow(1.0 - elev, 2.6);
    vec3 sky = mix(zenithCol, horizonCol, rayleighT);

    // Subtle warm anti-solar / horizon band near golden hour
    float sunDot = dot(rayDir, sunDir);
    float mieWide = atmoHenyeyGreenstein(sunDot, 0.68);
    float mieTight = atmoHenyeyGreenstein(sunDot, 0.92);

    vec3 mieTint = mix(vec3(1.0, 0.92, 0.80), vec3(1.0, 0.58, 0.26), goldenFactor);
    sky += mieTint * sunColor * (mieWide * 0.42 + mieTight * 0.28) * dayFactor * (0.45 + 0.55 * rayleighT);

    // Soft earthy ground hemisphere below horizon (prevents dark seam under valleys)
    if (rayDir.y < 0.0) {
        vec3 groundCol = mix(vec3(0.02, 0.025, 0.03), vec3(0.24, 0.23, 0.19) * (0.5 + 0.5 * sunColor), dayFactor);
        float belowT = smoothstep(0.0, -0.22, rayDir.y);
        sky = mix(horizonCol * 0.85, groundCol, belowT);
    }

    // Faint starfield at night/twilight
    if (nightFactor > 0.05 && rayDir.y > 0.05) {
        vec2 starCell = floor(rayDir.xz / max(rayDir.y + 0.25, 0.1) * 180.0);
        float s = atmoHash21(starCell);
        float star = smoothstep(0.9965, 0.9998, s) * nightFactor * smoothstep(0.05, 0.35, rayDir.y);
        sky += vec3(0.85, 0.90, 1.0) * star * 1.4;
    }

    return sky;
}

// Crisp limb-darkened Solar Disc + corona glow
vec3 evaluateSunDisc(vec3 rayDir, vec3 sunDir, vec3 sunColor) {
    float horizonVis = smoothstep(-0.04, 0.03, sunDir.y) * smoothstep(-0.01, 0.015, rayDir.y);
    if (horizonVis <= 0.001) return vec3(0.0);

    float cosAngle = clamp(dot(rayDir, sunDir), -1.0, 1.0);
    float angle = acos(cosAngle);
    float sunRadius = 0.020; // ~1.15 deg visual radius for cinematic fantasy sun
    float discMask = 1.0 - smoothstep(sunRadius * 0.82, sunRadius * 1.08, angle);
    float limb = sqrt(max(1.0 - clamp((angle / sunRadius) * (angle / sunRadius), 0.0, 1.0), 0.0));
    float corona = exp(-angle * 22.0) * 0.65;

    vec3 discCol = mix(vec3(1.0, 0.78, 0.45), vec3(1.0, 0.98, 0.92), limb) * sunColor;
    return (discCol * discMask * 4.5 + sunColor * corona) * horizonVis;
}

// Animated 2-layer procedural clouds (high wispy cirrus + sun-lit billowed cumulus)
vec4 evaluateProceduralClouds(vec3 rayDir, vec3 sunDir, vec3 sunColor, float time) {
    if (rayDir.y <= 0.01) return vec4(0.0);

    float sunElev = clamp(sunDir.y, -0.2, 1.0);
    float dayFactor    = smoothstep(-0.08, 0.20, sunElev);
    float goldenFactor = smoothstep(-0.08, 0.08, sunElev) * (1.0 - smoothstep(0.14, 0.48, sunElev));

    // Curved dome projection for natural horizon perspective
    vec2 skyUv = rayDir.xz / (rayDir.y + 0.16);
    float horizonFade = smoothstep(0.01, 0.18, rayDir.y);

    // Layer 1: High-altitude wispy cirrus streaks
    vec2 cirrusUv = skyUv * 0.22 + vec2(time * 0.0028, time * 0.0012);
    float cirrusWarp = atmoFbm(cirrusUv * 1.6);
    float cirrus = smoothstep(0.56, 0.84, atmoFbm(cirrusUv * vec2(1.0, 2.4) + cirrusWarp * 0.45)) * 0.35;

    // Layer 2: Mid-altitude billowed cumulus deck
    vec2 cumUv = skyUv * 0.42 + vec2(time * 0.0055, -time * 0.0022);
    float baseShape = atmoFbm(cumUv);
    float detail = atmoFbm(cumUv * 2.8 + vec2(baseShape * 0.9, -baseShape * 0.6));
    float density = smoothstep(0.47, 0.76, baseShape * 0.72 + detail * 0.28);

    // Directional sun-marching self-shadow approximation (lit tops vs. cool shaded undersides)
    vec2 sunStep = sunDir.xz / max(abs(sunDir.y) + 0.35, 0.35) * 0.14;
    float sunSample = atmoFbm(cumUv + sunStep);
    float lightTrans = exp(-max(sunSample - 0.38, 0.0) * 3.4);

    float sunDot = dot(rayDir, sunDir);
    float silverLining = atmoHenyeyGreenstein(sunDot, 0.76) * 1.35 * (1.0 - density * 0.55);

    vec3 cloudLit   = mix(vec3(0.98, 0.98, 1.0), vec3(1.0, 0.72, 0.44), goldenFactor) * sunColor * (0.85 + 0.45 * dayFactor);
    vec3 cloudShade = mix(vec3(0.04, 0.05, 0.09), mix(vec3(0.32, 0.42, 0.58), vec3(0.46, 0.36, 0.42), goldenFactor), dayFactor);

    vec3 cumCol = mix(cloudShade, cloudLit, clamp(lightTrans * 0.88 + 0.12, 0.0, 1.0));
    cumCol += sunColor * silverLining * dayFactor * 0.55;

    vec3 cirrusCol = mix(cloudShade * 1.1, cloudLit * 1.05, 0.75);

    float totalAlpha = clamp((density * 0.88 + cirrus * (1.0 - density * 0.7)) * horizonFade, 0.0, 0.94);
    vec3 finalCol = mix(cirrusCol, cumCol, clamp(density / max(density + cirrus, 1e-4), 0.0, 1.0));
    return vec4(finalCol, totalAlpha);
}

// Physically motivated Sky/Ground Hemisphere Ambient Fill
vec3 evaluateHemisphereAmbient(vec3 normal, vec3 sunDir, vec3 sunColor, float ao) {
    float dayFactor    = smoothstep(-0.08, 0.22, sunDir.y);
    float goldenFactor = smoothstep(-0.08, 0.08, sunDir.y) * (1.0 - smoothstep(0.14, 0.48, sunDir.y));

    vec3 skyFill = mix(vec3(0.03, 0.04, 0.08),
                       mix(vec3(0.24, 0.36, 0.56), vec3(0.34, 0.36, 0.48), goldenFactor),
                       dayFactor);
    vec3 groundBounce = mix(vec3(0.015, 0.018, 0.022),
                            vec3(0.16, 0.15, 0.10) * (0.65 + 0.35 * sunColor),
                            dayFactor);
    float hemi = normal.y * 0.5 + 0.5;
    return mix(groundBounce, skyFill, hemi) * ao;
}

// Unified Aerial Perspective & Valley Height Fog matching the sky sphere horizon seamlessly
vec3 applyAerialPerspective(vec3 litColor, vec3 worldPos, vec3 camPos, vec3 sunDir, vec3 sunColor,
                            float fogStart, float fogEnd) {
    vec3 toFrag = worldPos - camPos;
    float dist = length(toFrag);
    if (dist <= fogStart) return litColor;

    vec3 rayDir = toFrag / max(dist, 1e-4);
    float distT = clamp((dist - fogStart) / max(fogEnd - fogStart, 1.0), 0.0, 1.0);
    // Smooth exponential-squared horizon blend
    float fogFactor = 1.0 - exp(-distT * distT * 2.65);

    // Subtle valley height haze near lower terrain elevations
    float heightHaze = exp(-max(worldPos.y + 4.0, 0.0) * 0.035) * 0.22 * distT;
    fogFactor = clamp(fogFactor + heightHaze, 0.0, 0.96);

    vec3 horizonRay = normalize(vec3(rayDir.x, max(rayDir.y, 0.02), rayDir.z));
    vec3 fogColor = evaluateSkyScattering(horizonRay, sunDir, sunColor);
    return mix(litColor, fogColor, fogFactor);
}

// Gentle ACES Filmic Tone Mapping for AAA dynamic range without blown-out highlights
vec3 atmoTonemapACES(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

#endif
