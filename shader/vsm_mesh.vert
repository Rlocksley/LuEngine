#version 460
#include "vsm_common.glsl"

layout(location = 0) in vec3 inPosition;

struct Transform {
    mat4 model;
    mat4 normal;
    vec4 scale;
    vec4 rotation;
    vec4 position;
};

struct Material {
    uvec4 texturesIds;
    vec4 albedo;
    vec4 ambient;
    vec4 emission;
    float roughness;
    float metallic;
    uint emissionTextureId;
    uint pad0;
};

struct Mesh {
    Material material;
    uint transformId;
    uint pipelineId;
    uint meshInfoId;
    uint valid;
    uint localTransformId;
    uint flags;
    uint pad1;
    uint pad2;
};

layout(push_constant) uniform PushConstants {
    uvec4 poolInfo; // x = poolPagesX, y = poolPagesY, z = isDynamicPass (0=static, 1=dynamic)
} pc;

layout(set = 0, binding = 0) uniform VsmConfigBuffer {
    VsmConfigGpu vsmConfig;
};

layout(set = 0, binding = 1) readonly buffer VsmProjectionBuffer {
    VsmProjectionData projections[];
};

layout(set = 0, binding = 2) readonly buffer TransformBuffer {
    Transform transforms[];
};

layout(set = 0, binding = 3) readonly buffer MeshBuffer {
    Mesh meshes[];
};

layout(set = 0, binding = 4) readonly buffer DrawDataBuffer {
    VsmDrawInstanceData drawData[];
};

layout(set = 0, binding = 5) readonly buffer VsmPageTableBuffer {
    uvec2 pageTable[];
};

out gl_PerVertex {
    vec4 gl_Position;
    float gl_ClipDistance[4];
};

void main() {
    VsmDrawInstanceData dd = drawData[gl_InstanceIndex];
    Mesh mesh = meshes[dd.objectId];
    Transform worldT = transforms[mesh.transformId];
    Transform localT = transforms[mesh.localTransformId];
    VsmProjectionData proj = projections[dd.vsmId];

    uint dim = vsmConfig.virtualPagesDim;
    uint pageX = dd.virtualPageXY & 0xFFFFu;
    uint pageY = dd.virtualPageXY >> 16;
    uvec2 tPage = vsmToroidalPage(uvec2(pageX, pageY), proj.pageOffsetFlags.xy, dim);
    uint pageIdx = proj.meta.z + tPage.y * dim + tPage.x;
    uvec2 pt = pageTable[pageIdx];

    uint physIdx = (pc.poolInfo.z == 0u) ? (pt.x & 0xFFFFu) : (pt.y & 0xFFFFu);
    if (physIdx == VSM_INVALID_PHYS_PAGE) {
        // Cull degenerate triangle outside clip volume
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        gl_ClipDistance[0] = -1.0;
        gl_ClipDistance[1] = -1.0;
        gl_ClipDistance[2] = -1.0;
        gl_ClipDistance[3] = -1.0;
        return;
    }

    vec4 worldPos = worldT.model * localT.model * vec4(inPosition, 1.0);
    vec4 clip = proj.viewProj * worldPos;

    // Linear clip-space remap of virtual page (pageX, pageY) -> page-local [-clip.w, +clip.w]
    float N = float(dim);
    vec2 pClip = clip.xy * N + clip.w * (vec2(N - 1.0) - 2.0 * vec2(float(pageX), float(pageY)));

    // Hardware clip strictly to this 128x128 physical page tile
    gl_ClipDistance[0] =  pClip.x + clip.w;
    gl_ClipDistance[1] = -pClip.x + clip.w;
    gl_ClipDistance[2] =  pClip.y + clip.w;
    gl_ClipDistance[3] = -pClip.y + clip.w;

    // Map page-local clip coords into physical atlas tile (physX, physY)
    uint physX = physIdx % pc.poolInfo.x;
    uint physY = physIdx / pc.poolInfo.x;
    vec2 poolPages = vec2(pc.poolInfo.xy);
    vec2 tileHalf = 1.0 / poolPages;
    vec2 tileCenter = (2.0 * (vec2(float(physX), float(physY)) + vec2(0.5)) / poolPages) - 1.0;

    vec2 atlasClip = pClip * tileHalf + clip.w * tileCenter;
    gl_Position = vec4(atlasClip, clip.z, clip.w);
}
