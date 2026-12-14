#ifndef VSM_COMMON_GLSL
#define VSM_COMMON_GLSL

#define VSM_INVALID_PHYS_PAGE 0xFFFFu
#define VSM_FLAG_REQUESTED    (1u << 16)
#define VSM_FLAG_STATIC_VALID (1u << 17)
#define VSM_FLAG_STATIC_DIRTY (1u << 18)
#define VSM_FLAG_HAS_DYNAMIC  (1u << 19)

#define VSM_HZB_STRIDE        85u
#define VSM_HZB_ROOT_OFFSET   84u
#define VSM_MAX_DRAWS_PER_PASS 65536u

#define MESH_FLAG_CAST_SHADOW (1u << 0)
#define MESH_FLAG_IS_STATIC   (1u << 1)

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
    uint pad0;
};

struct VsmProjectionData {
    mat4 view;
    mat4 proj;
    mat4 viewProj;
    vec4 frustumPlanes[6];
    uvec4 meta;            // x=lightIndex, y=mapType, z=pageTableOffset, w=hzbOffset
    ivec4 pageOffsetFlags; // xy=scrollOffset, z=virtualPagesDim, w=flags (BIT0=invalidateAll, BIT1=dynamicLight)
    vec4 shadowParams;     // x=sourceRadius, y=normalBias, z=depthBias, w=texelWorldSize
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

struct VsmCountersGpu {
    DrawIndirectCommand clearTileCmd;
    DrawIndirectCommand copyTileCmd;
    uint freeStaticCount;
    uint freeStaticHead;
    uint dynamicAllocCount;
    uint staticDrawCount;
    uint dynamicDrawCount;
    uint pad0;
    uint pad1;
    uint pad2;
};

#endif
