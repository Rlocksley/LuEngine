#version 460
#include "vsm_common.glsl"

// Standard VSM shadow vertex shader for rigid (non-deforming) MeshPackage geometry.
// Used automatically whenever a MeshPipe does not specify a custom GraphicsPipelineConfig::vsmVertexShader.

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
    uvec4 poolInfo; // x = poolPagesX, y = poolPagesY, z = isDynamicPass (0=static, 1=dynamic), w = reserved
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
    uvec2 pt = pageTable[proj.meta.z + tPage.y * dim + tPage.x];

    uint physIdx = ((pc.poolInfo.z & 1u) == 0u) ? (pt.x & 0xFFFFu) : (pt.y & 0xFFFFu);
    if (physIdx == VSM_INVALID_PHYS_PAGE) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        gl_ClipDistance[0] = -1.0;
        gl_ClipDistance[1] = -1.0;
        gl_ClipDistance[2] = -1.0;
        gl_ClipDistance[3] = -1.0;
        return;
    }

    vec4 worldPos = worldT.model * localT.model * vec4(inPosition, 1.0);

    vec4 atlasClip;
    vec4 clipDist;
    vsmProjectToPhysicalTile(worldPos, proj, pageX, pageY, physIdx, pc.poolInfo.xy, dim, atlasClip, clipDist);
    gl_ClipDistance[0] = clipDist.x;
    gl_ClipDistance[1] = clipDist.y;
    gl_ClipDistance[2] = clipDist.z;
    gl_ClipDistance[3] = clipDist.w;
    gl_Position = atlasClip;
}
