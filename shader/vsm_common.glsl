#ifndef VSM_COMMON_GLSL
#define VSM_COMMON_GLSL

#define VSM_INVALID_PHYS_PAGE 0xFFFFu
#define VSM_FLAG_REQUESTED    (1u << 16)
#define VSM_FLAG_STATIC_VALID (1u << 17)
#define VSM_FLAG_STATIC_DIRTY (1u << 18)
#define VSM_FLAG_HAS_DYNAMIC  (1u << 19)

#define VSM_HZB_STRIDE                    85u
#define VSM_HZB_ROOT_OFFSET               84u
#define VSM_MAX_PIPE_SLOTS                8u
#define VSM_MAX_MESH_DRAWS_PER_SLOT          16384u
#define VSM_MAX_SKELETON_DRAWS_PER_SLOT      8192u
#define VSM_MAX_MULTIMESH_DRAWS_PER_SLOT     65536u
#define VSM_MAX_MULTIMESH_VISIBLE_INSTANCES  4194304u

#define MESH_FLAG_CAST_SHADOW (1u << 0)
#define MESH_FLAG_IS_STATIC   (1u << 1)
#define MULTIMESH_FLAG_NO_SHADOW (1u << 1)

struct VsmConfigGpu {
    mat4 invCameraViewProj;
    uint enabled;
    uint activeVsmCount;
    uint virtualPagesDim;
    uint pageSize;
    uint staticPoolPagesX;
    uint staticPoolPagesY;
    uint dynamicPoolPagesX;
    uint dynamicPoolPagesY;
    uint frameNumber;
    uint invalidationCount;
    uint filterMode;
    float time;
};

struct VsmProjectionData {
    mat4 view;
    mat4 proj;
    mat4 viewProj;
    vec4 frustumPlanes[6];
    uvec4 meta;               // x=lightIndex, y=mapType(0=point,1=spot,2=dir), z=pageTableOffset, w=hzbOffset
    ivec4 pageOffsetFlags;    // xy=toroidalScrollOffset, z=virtualPagesDim, w=flags (BIT0=invalidateAll, BIT1=dynamicLight, BIT2=toroidal)
    ivec4 scrollDelta;        // xy=scrollDelta (newOrigin - prevOrigin), z=clipmapLevelOrFace, w=0
    vec4 shadowParams;        // x=sourceRadius, y=normalBias, z=depthBias, w=texelWorldSize
    vec4 lightPosAndMaxDist;  // xyz=lightWorldPos, w=maxShadowDistance
};

struct VsmPhysicalPageMeta {
    uint ownerVsmId;
    uint ownerPageXY;
    uint lastUsedFrame;
    uint state; // 0 = FREE, 1 = STATIC_CACHED
};

struct VsmDrawInstanceData {
    uint objectId;
    uint vsmId;
    uint virtualPageXY;
    uint physicalPageXY;
};

struct DrawIndirectCommand {
    uint vertexCount;
    uint instanceCount;
    uint firstVertex;
    uint firstInstance;
};

struct DispatchIndirectCommand {
    uint x;
    uint y;
    uint z;
};

struct VsmCountersGpu {
    DrawIndirectCommand clearTileCmd;
    DrawIndirectCommand copyTileCmd;
    uint freeStaticCount;
    uint freeStaticHead;
    uint dynamicAllocCount;
    uint mmVisibleInstanceCount;
    uint staticDrawCount[VSM_MAX_PIPE_SLOTS];
    uint dynamicDrawCount[VSM_MAX_PIPE_SLOTS];
    uint skeletonDrawCount[VSM_MAX_PIPE_SLOTS];
    uint mmStaticDrawCount[VSM_MAX_PIPE_SLOTS];
    uint mmDynamicDrawCount[VSM_MAX_PIPE_SLOTS];
    DispatchIndirectCommand mmStaticCompactCmd[VSM_MAX_PIPE_SLOTS];
    DispatchIndirectCommand mmDynamicCompactCmd[VSM_MAX_PIPE_SLOTS];
};

// Maps a virtual page coordinate (px, py) to its toroidal pageTable slot using scrollOffset (dim must be power-of-2).
uvec2 vsmToroidalPage(uvec2 virtualPage, ivec2 scrollOffset, uint dim) {
    int mask = int(dim - 1u);
    return uvec2((ivec2(virtualPage) + scrollOffset) & mask);
}

// Selects cubemap face 0..5 matching kCubeFaceDirs (+X, -X, +Y, -Y, +Z, -Z).
uint vsmSelectPointFace(vec3 fromLight) {
    vec3 a = abs(fromLight);
    if (a.x >= a.y && a.x >= a.z) return (fromLight.x >= 0.0) ? 0u : 1u;
    if (a.y >= a.x && a.y >= a.z) return (fromLight.y >= 0.0) ? 2u : 3u;
    return (fromLight.z >= 0.0) ? 4u : 5u;
}

// Projects a world-space vertex into its target 128x128 physical atlas tile and computes
// hardware clip-plane distances (gl_ClipDistance[0..3]) to keep rasterization strictly within the tile.
void vsmProjectToPhysicalTile(
    vec4 worldPos,
    VsmProjectionData proj,
    uint pageX,
    uint pageY,
    uint physIdx,
    uvec2 poolPages,
    uint dim,
    out vec4 outAtlasClip,
    out vec4 outClipDist)
{
    vec4 clip = proj.viewProj * worldPos;
    float N = float(dim);
    vec2 pClip = clip.xy * N + clip.w * (vec2(N - 1.0) - 2.0 * vec2(float(pageX), float(pageY)));

    outClipDist = vec4(
         pClip.x + clip.w,
        -pClip.x + clip.w,
         pClip.y + clip.w,
        -pClip.y + clip.w
    );

    uint physX = physIdx % poolPages.x;
    uint physY = physIdx / poolPages.x;
    vec2 poolF = vec2(poolPages);
    vec2 tileHalf = 1.0 / poolF;
    vec2 tileCenter = (2.0 * (vec2(float(physX), float(physY)) + vec2(0.5)) / poolF) - 1.0;

    vec2 atlasClip = pClip * tileHalf + clip.w * tileCenter;
    outAtlasClip = vec4(atlasClip, clip.z, clip.w);
}

#endif
