#version 460
#extension GL_EXT_nonuniform_qualifier : require

layout(location = 0) in vec2 inTexUv;
layout(location = 1) in vec4 inColor;
layout(location = 2) in vec4 inOutlineColor;
layout(location = 3) in vec4 inShadowColor;
layout(location = 4) in vec4 inParams;            // x=outlineWidth, y=shadowOffX, z=shadowOffY, w=sdfFlag
layout(location = 5) flat in uvec2 inMeta;        // x=textureId, y=flags
layout(location = 6) in vec2 inDistFadeAndXRay;   // x=distFade, y=xRayAlpha

layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 3) uniform sampler2D textureArray[];
layout(set = 0, binding = 4) uniform sampler2D sceneDepthTex;

// 4-tap RGSS analytical-width SDF coverage (matches LuEngine's font_basic.frag quality)
float sampleSdfEdge(uint texId, vec2 uv, float edge) {
    vec2 texSize = vec2(textureSize(textureArray[nonuniformEXT(texId)], 0));
    vec2 duvdx = dFdx(uv);
    vec2 duvdy = dFdy(uv);

    float texelsPerPixel = 0.5 * (length(duvdx * texSize) + length(duvdy * texSize));
    float distPerPixel = texelsPerPixel * (0.5 / 8.0);
    float halfWidth = clamp(0.5 * distPerPixel, 1.0 / 255.0, 0.25);

    if (texelsPerPixel > 1.35) {
        float subHalfWidth = clamp(0.25 * distPerPixel, 1.0 / 255.0, 0.20);
        const vec2 o0 = vec2(-0.375, -0.125);
        const vec2 o1 = vec2( 0.125, -0.375);
        const vec2 o2 = vec2( 0.375,  0.125);
        const vec2 o3 = vec2(-0.125,  0.375);

        float s0 = texture(textureArray[nonuniformEXT(texId)], uv + duvdx * o0.x + duvdy * o0.y).a;
        float s1 = texture(textureArray[nonuniformEXT(texId)], uv + duvdx * o1.x + duvdy * o1.y).a;
        float s2 = texture(textureArray[nonuniformEXT(texId)], uv + duvdx * o2.x + duvdy * o2.y).a;
        float s3 = texture(textureArray[nonuniformEXT(texId)], uv + duvdx * o3.x + duvdy * o3.y).a;

        float c0 = smoothstep(edge - subHalfWidth, edge + subHalfWidth, s0);
        float c1 = smoothstep(edge - subHalfWidth, edge + subHalfWidth, s1);
        float c2 = smoothstep(edge - subHalfWidth, edge + subHalfWidth, s2);
        float c3 = smoothstep(edge - subHalfWidth, edge + subHalfWidth, s3);
        return 0.25 * (c0 + c1 + c2 + c3);
    }

    float value = texture(textureArray[nonuniformEXT(texId)], uv).a;
    return smoothstep(edge - halfWidth, edge + halfWidth, value);
}

void main() {
    uint texId = inMeta.x;
    float outlineW = clamp(inParams.x, 0.0, 0.35);
    vec2 shadowOffPx = inParams.yz;
    bool isSdf = inParams.w > 0.5;
    float distFade = inDistFadeAndXRay.x;

    vec4 accum = vec4(0.0);

    if (isSdf) {
        // Optional subtle drop shadow in UV space
        if (inShadowColor.a > 0.004 && (abs(shadowOffPx.x) > 0.01 || abs(shadowOffPx.y) > 0.01)) {
            vec2 duvdx = dFdx(inTexUv);
            vec2 duvdy = dFdy(inTexUv);
            vec2 shadowUv = inTexUv - (duvdx * shadowOffPx.x + duvdy * shadowOffPx.y);
            float shadowCov = sampleSdfEdge(texId, shadowUv, max(0.5 - outlineW * 0.5, 0.05));
            float sa = shadowCov * inShadowColor.a;
            accum = vec4(inShadowColor.rgb * sa, sa);
        }

        // Crisp analytical SDF outline
        if (outlineW > 0.001 && inOutlineColor.a > 0.004) {
            float outlineCov = sampleSdfEdge(texId, inTexUv, max(0.5 - outlineW, 0.05));
            float oa = outlineCov * inOutlineColor.a;
            vec4 outlineLayer = vec4(inOutlineColor.rgb * oa, oa);
            accum = outlineLayer + accum * (1.0 - outlineLayer.a);
        }

        // Foreground glyph fill
        float fillCov = sampleSdfEdge(texId, inTexUv, 0.5);
        float fa = fillCov * inColor.a;
        vec4 fillLayer = vec4(inColor.rgb * fa, fa);
        accum = fillLayer + accum * (1.0 - fillLayer.a);
    } else {
        float cov = texture(textureArray[nonuniformEXT(texId)], inTexUv).a;
        float a = cov * inColor.a;
        accum = vec4(inColor.rgb * a, a);
    }

    accum *= distFade;

    // Scene depth occlusion & X-Ray fade (Section 4)
    uint depthMode = (inMeta.y >> 4u) & 0x3u;
    if (depthMode != 2u) {
        vec2 depthUv = gl_FragCoord.xy / max(vec2(textureSize(sceneDepthTex, 0)), vec2(1.0));
        float sceneDepth = texture(sceneDepthTex, clamp(depthUv, vec2(0.0), vec2(1.0))).r;
        bool occluded = (gl_FragCoord.z > sceneDepth + 0.0005);
        if (occluded) {
            if (depthMode == 0u) {
                discard; // DepthTested
            } else {
                accum *= clamp(inDistFadeAndXRay.y, 0.0, 1.0); // DepthTestedXRay
            }
        }
    }

    if (accum.a < 0.004) {
        discard;
    }

    // Already premultiplied alpha
    outColor = accum;
}
