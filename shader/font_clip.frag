#version 460
#extension GL_EXT_nonuniform_qualifier : require

layout(location = 0) in vec2 inTexCoord;
layout(location = 1) in vec4 inColor;
layout(location = 2) flat in uint inTextureId;
layout(location = 3) flat in float inSdf;
layout(location = 4) in vec2 inClip;             // position in the clip rectangle (see font_clip.vert)

layout(location = 0) out vec4 outColor;

// the global texture array (TexturePackage); the font atlas stores its data in the alpha channel
layout(set = 0, binding = 3) uniform sampler2D textureArray[];

// Evaluates analytical-width SDF coverage at a UV coordinate, with 4-tap rotated-grid supersampling (RGSS)
// when minified (small text rendered from a larger SDF atlas) so thin strokes never alias or drop out.
float sampleSdfCoverage(uint texId, vec2 uv) {
    vec2 texSize = vec2(textureSize(textureArray[nonuniformEXT(texId)], 0));
    vec2 duvdx = dFdx(uv);
    vec2 duvdy = dFdy(uv);

    // Screen-space footprint in atlas texels (affine across the glyph quad, immune to medial-axis fwidth collapse)
    float texelsPerPixel = 0.5 * (length(duvdx * texSize) + length(duvdy * texSize));

    // FreeType FT_RENDER_MODE_SDF default spread = 8 atlas pixels -> 0.5 / 8.0 distance units per texel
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

        float c0 = smoothstep(0.5 - subHalfWidth, 0.5 + subHalfWidth, s0);
        float c1 = smoothstep(0.5 - subHalfWidth, 0.5 + subHalfWidth, s1);
        float c2 = smoothstep(0.5 - subHalfWidth, 0.5 + subHalfWidth, s2);
        float c3 = smoothstep(0.5 - subHalfWidth, 0.5 + subHalfWidth, s3);
        return 0.25 * (c0 + c1 + c2 + c3);
    }

    float value = texture(textureArray[nonuniformEXT(texId)], uv).a;
    return smoothstep(0.5 - halfWidth, 0.5 + halfWidth, value);
}

// Like font_basic.frag + discards everything outside of the clip rectangle of Component::Text::clip.
void main() {
    float coverage = (inSdf > 0.5)
        ? sampleSdfCoverage(inTextureId, inTexCoord)
        : texture(textureArray[nonuniformEXT(inTextureId)], inTexCoord).a;

    float alpha = coverage * inColor.a;
    bool clipped = any(lessThan(inClip, vec2(0.0))) || any(greaterThan(inClip, vec2(1.0)));
    if (alpha < 0.004 || clipped) {
        discard;     // transparent texels must not write depth, they would hide glyphs of lower layers
    }
    outColor = vec4(inColor.rgb, alpha);
}
