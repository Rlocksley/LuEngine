#version 460
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_ARB_shader_draw_parameters : require
#include "vsm_common.glsl"
#include "foliage_wind.glsl"

// Specialized VSM shadow vertex shader for MultiMeshPipe::FoliageCompact (Foliage48 grass blades).
// Registered via GraphicsPipelineConfig::vsmVertexShader in GrassModule.hpp.
// Shares foliage_wind.glsl with multi_mesh_foliage_compact.vert for 1:1 blade-to-shadow lock.

layout(location = 0) in vec3 inPosition;

struct Transform {
    mat4 model;
    mat4 normal;
    vec4 scale;
    vec4 rotation;
    vec4 position;
};

struct FoliageInstance {
    vec4 posScale;     // xyz = local position, w = height scale
    vec4 rotBendPhase; // x = yaw, y = natural arch stiffness/curve, z = width scale, w = per-blade phase
    vec4 colorAoType;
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

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer FoliageBuffer {
    FoliageInstance values[];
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
    FoliageBuffer folBuf = FoliageBuffer(mm.meshInstanceBufferAddress[bufSlot]);
    FoliageInstance inst = folBuf.values[instIdx];
    MultiMeshParams mp = mmParams[dd.objectId];

    float h = clamp(inPosition.y, 0.0, 1.0);
    float yaw = inst.rotBendPhase.x;
    float naturalArch = inst.rotBendPhase.y;
    float widthScale = inst.rotBendPhase.z;
    float phase = inst.rotBendPhase.w;
    float heightScale = inst.posScale.w;

    vec3 baseLocal = inst.posScale.xyz;
    vec3 baseWorld = (parentT.model * vec4(baseLocal, 1.0)).xyz;

    // Smooth circular distance fade (12m -> 20m from camera) for directional grass shadows so
    // grass shadows never terminate on a hard square clipmap-level boundary.
    if (proj.meta.y == 2u) {
        float distXZ = length(baseWorld.xz - proj.lightPosAndMaxDist.xz);
        float shadowFade = 1.0 - smoothstep(12.0, 20.0, distXZ);
        if (shadowFade <= 0.001) {
            gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
            gl_ClipDistance[0] = -1.0;
            gl_ClipDistance[1] = -1.0;
            gl_ClipDistance[2] = -1.0;
            gl_ClipDistance[3] = -1.0;
            return;
        }
        heightScale *= shadowFade;
        widthScale *= mix(0.35, 1.0, shadowFade);
    }

    float cYaw = cos(yaw);
    float sYaw = sin(yaw);
    vec2 bladeForward = vec2(-sYaw, cYaw);

    vec3 localP = vec3(inPosition.x * widthScale, inPosition.y * heightScale, inPosition.z * widthScale);
    vec3 p = vec3(localP.x * cYaw - localP.z * sYaw, localP.y, localP.x * sYaw + localP.z * cYaw);
    vec3 dummyN = vec3(0.0, 1.0, 0.0);
    float dummyGust = 0.0;

    // Exact same deformation as multi_mesh_foliage_compact.vert (via foliage_wind.glsl)
    foliageDeformBlade(p, dummyN, baseWorld, bladeForward, h, naturalArch, phase, vsmConfig.time, mp.params, dummyGust);

    vec4 worldPos = parentT.model * vec4(baseLocal + p, 1.0);

    vec4 atlasClip;
    vec4 clipDist;
    vsmProjectToPhysicalTile(worldPos, proj, pageX, pageY, physIdx, pc.poolInfo.xy, dim, atlasClip, clipDist);
    gl_ClipDistance[0] = clipDist.x;
    gl_ClipDistance[1] = clipDist.y;
    gl_ClipDistance[2] = clipDist.z;
    gl_ClipDistance[3] = clipDist.w;
    gl_Position = atlasClip;
}
