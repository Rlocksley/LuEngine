#version 460
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_ARB_shader_draw_parameters : require
#include "foliage_wind.glsl"

layout(location = 0) in vec3 inPosition; // x = width across blade, y = height [0..1], z = midrib V-depth
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec4 inColor;
layout(location = 3) in vec2 inTexCoord; // x = across [0..1] (0.5 = midrib), y = height along blade [0..1]

layout(location = 0) out vec3 outWorldNormal;
layout(location = 1) out vec3 outColor;
layout(location = 2) out float outHeight01;
layout(location = 3) out float outRootAo;
layout(location = 4) out vec3 outWorldPos;
layout(location = 5) out float outGust;
layout(location = 6) out float outMidrib;
layout(location = 7) out vec3 outBladeTangent;
layout(location = 8) out vec3 outShadingParams; // x = dewWetness, y = bladeTranslucency, z = sssStrength
layout(location = 9) flat out uint outMultiMeshId;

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
    vec4 colorAoType;  // rgb = tint variation, w = root AO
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

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer FoliageInstanceBuffer {
    FoliageInstance values[];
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

layout(set = 0, binding = 1, std430) readonly buffer ParentTransformBuffer {
    Transform values[];
} parentTransforms;

layout(set = 0, binding = 2, std430) readonly buffer MultiMeshBuffer {
    MultiMesh values[];
} multiMeshes;

layout(set = 0, binding = 3, std430) readonly buffer MultiMeshParamsBuffer {
    MultiMeshParams values[];
} multiMeshParams;

layout(set = 0, binding = 9, std430) readonly buffer MultiMeshCullStateBuffer {
    vec4 values[];
} cullStates;

void main() {
    MultiMesh mesh = multiMeshes.values[gl_DrawID];
    FoliageInstanceBuffer instBuf = FoliageInstanceBuffer(mesh.meshInstanceBufferAddress[0]);
    FoliageInstance inst = instBuf.values[gl_InstanceIndex];
    Transform parent = parentTransforms.values[mesh.transformId];
    MultiMeshParams mp = multiMeshParams.values[gl_DrawID];

    float h = clamp(inTexCoord.y, 0.0, 1.0);
    float yaw = inst.rotBendPhase.x;
    float naturalArch = inst.rotBendPhase.y;
    float widthScale = inst.rotBendPhase.z;
    float phase = inst.rotBendPhase.w;
    float heightScale = inst.posScale.w;

    vec3 baseLocal = inst.posScale.xyz;
    vec3 baseWorld = (parent.model * vec4(baseLocal, 1.0)).xyz;

    // Build blade in local space with subtle view-dependent edge-on thickening
    float cYaw = cos(yaw);
    float sYaw = sin(yaw);
    vec2 bladeForward = vec2(-sYaw, cYaw);

    vec3 toCam = normalize(camera.camPos.xyz - baseWorld);
    float edgeOn = 1.0 - abs(dot(bladeForward, normalize(toCam.xz + vec2(1e-4))));
    vec4 cullState = cullStates.values[gl_DrawID];
    float thinWidthBoost = (cullState.y > 1.01) ? clamp(sqrt(cullState.y), 1.0, 1.75) : 1.0;
    float effectiveWidth = widthScale * thinWidthBoost * (1.0 + 0.35 * edgeOn * (1.0 - 0.5 * h));

    vec3 localP = vec3(inPosition.x * effectiveWidth, inPosition.y * heightScale, inPosition.z * effectiveWidth);
    vec3 localN = normalize(inNormal);

    // Rotate cross-section by blade's individual yaw
    vec3 p = vec3(localP.x * cYaw - localP.z * sYaw, localP.y, localP.x * sYaw + localP.z * cYaw);
    vec3 n = vec3(localN.x * cYaw - localN.z * sYaw, localN.y, localN.x * sYaw + localN.z * cYaw);

    // Shared rolling wind, cantilever droop, and interactive trampling (foliage_wind.glsl)
    float combinedGust = 0.0;
    vec3 bladeTangent = vec3(0.0, 1.0, 0.0);
    vec3 dummyP = p;
    foliageDeformBlade(p, n, baseWorld, bladeForward, h, naturalArch, phase, camera.time, mp.params, combinedGust);
    // Deform blade longitudinal axis tangent in lockstep for anisotropic specular sheen
    float dummyGust = 0.0;
    foliageDeformBlade(dummyP, bladeTangent, baseWorld, bladeForward, h, naturalArch, phase, camera.time, mp.params, dummyGust);

    vec4 worldPosition = parent.model * vec4(baseLocal + p, 1.0);
    gl_Position = camera.viewProjection * worldPosition;

    // Slight upward normal bias near the root blends seamlessly into the terrain
    vec3 worldN = normalize((parent.normal * vec4(n, 0.0)).xyz);
    outWorldNormal = normalize(mix(vec3(0.0, 1.0, 0.0), worldN, 0.35 + 0.65 * h));
    outBladeTangent = normalize((parent.normal * vec4(bladeTangent, 0.0)).xyz);
    outColor = inColor.rgb * inst.colorAoType.rgb;
    outHeight01 = h;
    outRootAo = inst.colorAoType.w;
    outWorldPos = worldPosition.xyz;
    outGust = combinedGust;
    outMidrib = 1.0 - abs(inTexCoord.x * 2.0 - 1.0); // 1 along central midrib, 0 at edges
    float dew = (mp.params[6].y > 0.0) ? mp.params[6].y : 0.18;
    float sssStr = (mp.params[6].z > 0.0) ? mp.params[6].z : 0.62;
    outShadingParams = vec3(dew, clamp(inColor.a, 0.15, 1.0), sssStr);
    outMultiMeshId = gl_DrawID;
}
