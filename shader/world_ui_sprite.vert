#version 460

layout(location = 0) out vec2 outLocalUv;          // [0..1] quad UV for SDF evaluation
layout(location = 1) out vec2 outTexUv;            // Sub-rect UV for Texture mode
layout(location = 2) out vec4 outColor;
layout(location = 3) out vec4 outSecondaryColor;
layout(location = 4) out vec4 outBorderColor;
layout(location = 5) out vec4 outShapeParams;      // fill, delayedFill, cornerRadius, borderWidth
layout(location = 6) flat out uvec4 outMeta;       // x = kind, y = textureId, z = depthMode, w = flags
layout(location = 7) out vec2 outAspectAndFade;    // x = width/height aspect, y = distance fade
layout(location = 8) out float outXRayAlpha;

struct Transform {
    mat4 model;
    mat4 normal;
    vec4 scale;
    vec4 rotation;
    vec4 position;
};

struct WorldSpriteGpu {
    vec4 anchorOffsetAndScale; // xyz = offset + anim delta, w = anim scaleX
    vec4 offsetAndSize;        // xy = screenOffsetPx, zw = size (x, y)
    vec4 uvRect;               // u0, v0, u1, v1
    vec4 color;
    vec4 secondaryColor;
    vec4 borderColor;
    vec4 shapeParams;          // fill, delayedFill, cornerRadius, borderWidth
    vec4 animParams;           // pivotX, pivotY, totalRotRad, xRayAlpha
    vec4 distParams;           // fadeStart, fadeEnd, maxDist, refDist
    vec4 clampAndScale;        // minScale, maxScale, screenMargin, anim scaleY
    uint transformId;
    uint kind;
    uint textureId;
    uint flags;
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

layout(std430, set = 0, binding = 2) readonly buffer SpriteBuffer {
    WorldSpriteGpu sprites[];
};

// Procedural quad (two triangles, CCW in UV space: (0,0) top-left, (1,1) bottom-right)
const vec2 kCorners[6] = vec2[6](
    vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0),
    vec2(0.0, 1.0), vec2(1.0, 0.0), vec2(1.0, 1.0)
);

void main() {
    uint spriteId = uint(gl_InstanceIndex);
    vec2 corner = kCorners[uint(gl_VertexIndex) % 6u];

    WorldSpriteGpu s = sprites[spriteId];
    uint space     = s.flags & 0x3u;
    uint scaleMode = (s.flags >> 2u) & 0x3u;
    uint depthMode = (s.flags >> 4u) & 0x3u;
    bool clampEdge = ((s.flags >> 6u) & 0x1u) != 0u;

    // Mandatory TransformGpu: read live world transform directly from GPU buffer
    mat4 ownerModel = transforms[s.transformId].model;
    vec3 anchorWorld = ownerModel[3].xyz + s.anchorOffsetAndScale.xyz;

    float dist = max(distance(anchorWorld, camera.camPos.xyz), 0.001);
    float fadeStart = s.distParams.x;
    float fadeEnd = s.distParams.y;
    float distFade = 1.0;
    if (fadeEnd > fadeStart && fadeEnd > 0.0) {
        distFade = 1.0 - smoothstep(fadeStart, fadeEnd, dist);
    }

    vec2 animScale = vec2(s.anchorOffsetAndScale.w, s.clampAndScale.w);
    vec2 size = s.offsetAndSize.zw * animScale;
    vec2 pivot = s.animParams.xy;
    float rot = s.animParams.z;

    // Local quad corner centered on pivot (y down in local UI space -> flip sign for world +Y up)
    vec2 local = (corner - pivot) * size;
    float cr = cos(rot);
    float sr = sin(rot);
    vec2 rotated = vec2(cr * local.x - sr * local.y, sr * local.x + cr * local.y);

    vec4 clipPos;
    if (space == 0u) {
        // ScreenSpaceProjected: project anchor to NDC, offset in exact screen pixels
        vec4 anchorClip = camera.viewProjection * vec4(anchorWorld, 1.0);
        vec2 screenSize = max(camera.screenSize, vec2(1.0));
        vec2 ndc = (anchorClip.w > 0.0001) ? (anchorClip.xy / anchorClip.w) : vec2(0.0, 2.0);
        if (anchorClip.w <= 0.0001 && clampEdge) {
            // Reflect behind-camera points cleanly to the bottom/edge
            ndc = -normalize(anchorClip.xy + vec2(0.0001)) * 1.2;
        }
        if (clampEdge) {
            float margin = s.clampAndScale.z;
            vec2 maxNdc = max(vec2(0.1), vec2(1.0) - (2.0 * margin) / screenSize);
            ndc = clamp(ndc, -maxNdc, maxNdc);
        }

        float scaleFactor = 1.0;
        if (scaleMode == 2u) {
            float refDist = max(s.distParams.w, 0.1);
            scaleFactor = clamp(refDist / dist, s.clampAndScale.x, s.clampAndScale.y);
        }

        vec2 pxOffset = s.offsetAndSize.xy + rotated * scaleFactor;
        vec2 ndcOffset = (pxOffset * 2.0) / screenSize;
        float z = (anchorClip.w > 0.0001) ? clamp(anchorClip.z / anchorClip.w, 0.0, 1.0) : 0.0;
        clipPos = vec4(ndc + ndcOffset, z, 1.0);
    } else {
        // Extract camera right/up basis from view matrix (columns in row-major inverse = rows of view)
        vec3 camRight = normalize(vec3(camera.view[0][0], camera.view[1][0], camera.view[2][0]));
        vec3 camUp    = normalize(vec3(camera.view[0][1], camera.view[1][1], camera.view[2][1]));

        vec3 rightAxis = camRight;
        vec3 upAxis    = camUp;
        if (space == 2u) {
            // WorldBillboardCylindricalY: upright around world +Y
            upAxis = vec3(0.0, 1.0, 0.0);
            rightAxis = normalize(cross(camera.camDir.xyz, upAxis));
            if (length(rightAxis) < 0.001) rightAxis = camRight;
        } else if (space == 3u) {
            // WorldOriented3D: full 3D orientation from owner TransformGpu matrix
            rightAxis = normalize(ownerModel[0].xyz);
            upAxis    = normalize(ownerModel[1].xyz);
        }

        // Convert size to world units based on scaleMode
        vec2 worldOffset = rotated;
        if (scaleMode == 0u) {
            // ConstantScreenSize: convert pixel size to world units at anchor depth
            vec4 anchorClip = camera.viewProjection * vec4(anchorWorld, 1.0);
            float w = max(anchorClip.w, 0.001);
            float pxToWorld = (2.0 * w) / max(camera.screenSize.y * abs(camera.projection[1][1]), 1.0);
            worldOffset = rotated * pxToWorld;
        } else if (scaleMode == 2u) {
            // ClampedPerspective
            float refDist = max(s.distParams.w, 0.1);
            float factor = clamp(refDist / dist, s.clampAndScale.x, s.clampAndScale.y);
            worldOffset = rotated * factor;
        }

        // Local UI y points down; world upAxis points up
        vec3 worldPos = anchorWorld + rightAxis * worldOffset.x - upAxis * worldOffset.y;
        clipPos = camera.viewProjection * vec4(worldPos, 1.0);

        // Apply optional screen-space pixel stacking offset (name above health bar)
        if (dot(s.offsetAndSize.xy, s.offsetAndSize.xy) > 0.0) {
            vec2 ndcOff = (s.offsetAndSize.xy * 2.0) / max(camera.screenSize, vec2(1.0));
            clipPos.xy += ndcOff * clipPos.w;
        }
    }

    gl_Position = clipPos;
    outLocalUv = corner;
    outTexUv = mix(s.uvRect.xy, s.uvRect.zw, corner);
    outColor = s.color;
    outSecondaryColor = s.secondaryColor;
    outBorderColor = s.borderColor;
    outShapeParams = s.shapeParams;
    outMeta = uvec4(s.kind, s.textureId, depthMode, s.flags);
    outAspectAndFade = vec2(max(size.x, 0.0001) / max(size.y, 0.0001), distFade);
    outXRayAlpha = s.animParams.w;
}
