#version 460
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_ARB_shader_draw_parameters : require
#include "vsm_common.glsl"

// Standard VSM shadow vertex shader for rigid (non-deforming) Full256 MultiMeshPackage geometry.
// Used automatically whenever a MultiMeshPipe does not specify a custom GraphicsPipelineConfig::vsmVertexShader.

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

struct Full256Instance {
    Material material;
    Transform transform;
};

struct MultiMesh {
    uint transformId;
    uint computePipeId;
    uint pipelineId;
    uint meshInfoId;
    uint size;
    uint valid;
    uint mode;
    uint format;
    uint64_t meshInstanceBufferAddress[2];
    vec4 cullSphere;
};

struct MultiMeshParams {
    vec4 params[8];
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Full256Buffer {
    Full256Instance values[];
};

layout(push_constant) uniform PushConstants {
    // x = poolPagesX, y = poolPagesY, z = bit0:isDynamicPass | bit1:pingPongSlot, w = drawDataBase
    uvec4 poolInfo;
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

layout(set = 0, binding = 3) readonly buffer MultiMeshBuffer {
    MultiMesh multiMeshes[];
};

layout(set = 0, binding = 4) readonly buffer MultiMeshParamsBuffer {
    MultiMeshParams mmParams[];
};

layout(set = 0, binding = 5) readonly buffer DrawDataBuffer {
    VsmDrawInstanceData drawData[];
};

layout(set = 0, binding = 6) readonly buffer VsmPageTableBuffer {
    uvec2 pageTable[];
};

layout(set = 0, binding = 7) readonly buffer VisibleInstancesBuffer {
    uint mmVisibleInstances[];
};

out gl_PerVertex {
    vec4 gl_Position;
    float gl_ClipDistance[4];
};

void main() {
    VsmDrawInstanceData dd = drawData[pc.poolInfo.w + uint(gl_DrawIDARB)];
    MultiMesh mm = multiMeshes[dd.objectId];
    Transform parentT = transforms[mm.transformId];
    VsmProjectionData proj = projections[dd.vsmId];

    uint dim = vsmConfig.virtualPagesDim;
    uint pageX = dd.virtualPageXY & 0xFFFFu;
    uint pageY = dd.virtualPageXY >> 16;
    uvec2 tPage = vsmToroidalPage(uvec2(pageX, pageY), proj.pageOffsetFlags.xy, dim);
    uvec2 pt = pageTable[proj.meta.z + tPage.y * dim + tPage.x];

    uint instIdx = mmVisibleInstances[gl_InstanceIndex];
    uint isDynamicPass = pc.poolInfo.z & 1u;
    uint physIdx = (isDynamicPass == 0u) ? (pt.x & 0xFFFFu) : (pt.y & 0xFFFFu);
    if (physIdx == VSM_INVALID_PHYS_PAGE || instIdx >= mm.size) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        gl_ClipDistance[0] = -1.0;
        gl_ClipDistance[1] = -1.0;
        gl_ClipDistance[2] = -1.0;
        gl_ClipDistance[3] = -1.0;
        return;
    }

    uint pingPongSlot = (pc.poolInfo.z >> 1) & 1u;
    uint bufSlot = (mm.mode == 2u) ? pingPongSlot : 0u;
    Full256Buffer instBuf = Full256Buffer(mm.meshInstanceBufferAddress[bufSlot]);
    Full256Instance inst = instBuf.values[instIdx];
    vec4 worldPos = parentT.model * inst.transform.model * vec4(inPosition, 1.0);

    vec4 atlasClip;
    vec4 clipDist;
    vsmProjectToPhysicalTile(worldPos, proj, pageX, pageY, physIdx, pc.poolInfo.xy, dim, atlasClip, clipDist);
    gl_ClipDistance[0] = clipDist.x;
    gl_ClipDistance[1] = clipDist.y;
    gl_ClipDistance[2] = clipDist.z;
    gl_ClipDistance[3] = clipDist.w;
    gl_Position = atlasClip;
}
