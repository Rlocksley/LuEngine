#version 460

layout(location = 0) out vec2 outTexUv;
layout(location = 1) out vec4 outColor;
layout(location = 2) out vec4 outOutlineColor;
layout(location = 3) out vec4 outShadowColor;
layout(location = 4) out vec4 outParams;           // x=outlineWidth, y=shadowOffX, z=shadowOffY, w=sdfFlag
layout(location = 5) flat out uvec2 outMeta;        // x=textureId, y=flags
layout(location = 6) out vec2 outDistFadeAndXRay;   // x=distFade, y=xRayAlpha

struct Transform {
    mat4 model;
    mat4 normal;
    vec4 scale;
    vec4 rotation;
    vec4 position;
};

struct WorldGlyphGpu {
    vec4 anchorOffsetAndScale; // xyz = offset + anim delta, w = anim scale
    vec4 glyphRect;            // xy = local offset (already laid out around pivot), zw = size
    vec4 uvRect;               // u0, v0, u1, v1 in FontAtlas
    vec4 color;
    vec4 outlineColor;
    vec4 shadowColor;
    vec4 params;               // x=outlineWidth, y=shadowOffX, z=shadowOffY, w=sdfFlag
    vec4 anchorMeta;           // x=totalRotRad, y=xRayAlpha, z=fadeStart, w=fadeEnd
    uint transformId;
    uint textureId;
    uint flags;
    uint glyphIndex;
    uint revealCount;
    float screenOffsetPxX;
    float screenOffsetPxY;
    float maxDist;
    int  sortBias;
    uint pad0;
    uint pad1;
    uint pad2;
};

layout(set = 0, binding = 0) uniform CameraBuffer {
    vec4 frustumPlanes[6];
    mat4 projection;
    mat4 view;
    mat4 viewProjection;
    mat4 inverseProjection;
    vec4 camPos;
    vec4 camDir;
    vec2 screenSize;
    float nearClip;
    float farClip;
    float deltaTime;
    float time;
} camera;

layout(std430, set = 0, binding = 1) readonly buffer TransformBuffer {
    Transform transforms[];
};

layout(std430, set = 0, binding = 2) readonly buffer GlyphBuffer {
    WorldGlyphGpu glyphs[];
};

const vec2 kCorners[6] = vec2[6](
    vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0),
    vec2(0.0, 1.0), vec2(1.0, 0.0), vec2(1.0, 1.0)
);

void main() {
    uint glyphId = uint(gl_InstanceIndex);
    vec2 corner = kCorners[uint(gl_VertexIndex) % 6u];

    WorldGlyphGpu g = glyphs[glyphId];
    uint space     = g.flags & 0x3u;
    uint scaleMode = (g.flags >> 2u) & 0x3u;
    bool clampEdge = ((g.flags >> 6u) & 0x1u) != 0u;

    // Mandatory TransformGpu live world anchor
    mat4 ownerModel = transforms[g.transformId].model;
    vec3 anchorWorld = ownerModel[3].xyz + g.anchorOffsetAndScale.xyz;

    float dist = max(distance(anchorWorld, camera.camPos.xyz), 0.001);
    float fadeStart = g.anchorMeta.z;
    float fadeEnd = g.anchorMeta.w;
    float distFade = 1.0;
    if (fadeEnd > fadeStart && fadeEnd > 0.0) {
        distFade = 1.0 - smoothstep(fadeStart, fadeEnd, dist);
    }

    // Rotate the glyph corner around the shared text-block pivot so the entire word rotates rigidly
    float animScale = g.anchorOffsetAndScale.w;
    vec2 local = (g.glyphRect.xy + corner * g.glyphRect.zw) * animScale;
    float rot = g.anchorMeta.x;
    float cr = cos(rot);
    float sr = sin(rot);
    vec2 rotated = vec2(cr * local.x - sr * local.y, sr * local.x + cr * local.y);
    vec2 screenOff = vec2(g.screenOffsetPxX, g.screenOffsetPxY);

    vec4 clipPos;
    if (space == 0u) {
        // ScreenSpaceProjected
        vec4 anchorClip = camera.viewProjection * vec4(anchorWorld, 1.0);
        vec2 screenSize = max(camera.screenSize, vec2(1.0));
        vec2 ndc = (anchorClip.w > 0.0001) ? (anchorClip.xy / anchorClip.w) : vec2(0.0, 2.0);
        if (anchorClip.w <= 0.0001 && clampEdge) {
            ndc = -normalize(anchorClip.xy + vec2(0.0001)) * 1.2;
        }
        if (clampEdge) {
            vec2 maxNdc = max(vec2(0.1), vec2(1.0) - (96.0 / screenSize));
            ndc = clamp(ndc, -maxNdc, maxNdc);
        }
        vec2 pxOffset = screenOff + rotated;
        vec2 ndcOffset = (pxOffset * 2.0) / screenSize;
        float z = (anchorClip.w > 0.0001) ? clamp(anchorClip.z / anchorClip.w, 0.0, 1.0) : 0.0;
        clipPos = vec4(ndc + ndcOffset, z, 1.0);
    } else {
        vec3 camRight = normalize(vec3(camera.view[0][0], camera.view[1][0], camera.view[2][0]));
        vec3 camUp    = normalize(vec3(camera.view[0][1], camera.view[1][1], camera.view[2][1]));

        vec3 rightAxis = camRight;
        vec3 upAxis    = camUp;
        if (space == 2u) {
            upAxis = vec3(0.0, 1.0, 0.0);
            rightAxis = normalize(cross(camera.camDir.xyz, upAxis));
            if (length(rightAxis) < 0.001) rightAxis = camRight;
        } else if (space == 3u) {
            rightAxis = normalize(ownerModel[0].xyz);
            upAxis    = normalize(ownerModel[1].xyz);
        }

        vec2 worldOffset = rotated;
        if (scaleMode == 0u) {
            // ConstantScreenSize: convert pixels to world units at anchor depth
            vec4 anchorClip = camera.viewProjection * vec4(anchorWorld, 1.0);
            float w = max(anchorClip.w, 0.001);
            float pxToWorld = (2.0 * w) / max(camera.screenSize.y * abs(camera.projection[1][1]), 1.0);
            worldOffset = rotated * pxToWorld;
        } else if (scaleMode == 2u) {
            float factor = clamp(10.0 / dist, 0.5, 1.5);
            worldOffset = rotated * factor;
        }

        vec3 worldPos = anchorWorld + rightAxis * worldOffset.x - upAxis * worldOffset.y;
        clipPos = camera.viewProjection * vec4(worldPos, 1.0);

        if (dot(screenOff, screenOff) > 0.0) {
            vec2 ndcOff = (screenOff * 2.0) / max(camera.screenSize, vec2(1.0));
            clipPos.xy += ndcOff * clipPos.w;
        }
    }

    gl_Position = clipPos;
    outTexUv = mix(g.uvRect.xy, g.uvRect.zw, corner);
    outColor = g.color;
    outOutlineColor = g.outlineColor;
    outShadowColor = g.shadowColor;
    outParams = g.params;
    outMeta = uvec2(g.textureId, g.flags);
    outDistFadeAndXRay = vec2(distFade, g.anchorMeta.y);
}
