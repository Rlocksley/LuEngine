#version 460
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_ARB_shader_draw_parameters : require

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

// ---- Smooth 2D value noise for spatially correlated rolling wind fields ----
float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float noise2(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float a = hash12(i);
    float b = hash12(i + vec2(1.0, 0.0));
    float c = hash12(i + vec2(0.0, 1.0));
    float d = hash12(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// Rotates a 3D point/normal in the vertical plane aligned with `dirXZ` by angle `theta`
// (arc-length-preserving cantilever bend: roots stay planted, tips curve naturally).
void bendAlongDir(inout vec3 p, inout vec3 n, vec2 dirXZ, float theta) {
    float c = cos(theta);
    float s = sin(theta);
    // Project onto bend axis (dirXZ) and perpendicular axis
    float along = dot(p.xz, dirXZ);
    vec2 perp = p.xz - dirXZ * along;

    float newAlong = along * c + p.y * s;
    float newY     = p.y * c - along * s;
    p.xz = perp + dirXZ * newAlong;
    p.y  = newY;

    float nAlong = dot(n.xz, dirXZ);
    vec2 nPerp = n.xz - dirXZ * nAlong;
    float newNAlong = nAlong * c + n.y * s;
    float newNY     = n.y * c - nAlong * s;
    n.xz = nPerp + dirXZ * newNAlong;
    n.y  = newNY;
}

void main() {
    MultiMesh mesh = multiMeshes.values[gl_DrawID];
    FoliageInstanceBuffer instBuf = FoliageInstanceBuffer(mesh.meshInstanceBufferAddress[0]);
    FoliageInstance inst = instBuf.values[gl_InstanceIndex];
    Transform parent = parentTransforms.values[mesh.transformId];
    MultiMeshParams mp = multiMeshParams.values[gl_DrawID];

    // params[0] = (windDir.x, windDir.z, windStrength, windSpeed)
    // params[1] = (macroFreq, mesoFreq, microFlutter, bendStiffness)
    vec2 windDir = (length(mp.params[0].xy) > 1e-4) ? normalize(mp.params[0].xy) : vec2(0.92, 0.38);
    float windStrength = mp.params[0].z;
    float windSpeed = mp.params[0].w;
    float macroFreq = max(mp.params[1].x, 0.02);
    float mesoFreq  = max(mp.params[1].y, 0.05);
    float microAmp  = mp.params[1].z;
    float stiffness = max(mp.params[1].w, 0.2);

    float h = clamp(inTexCoord.y, 0.0, 1.0);
    float yaw = inst.rotBendPhase.x;
    float naturalArch = inst.rotBendPhase.y;
    float widthScale = inst.rotBendPhase.z;
    float phase = inst.rotBendPhase.w;
    float heightScale = inst.posScale.w;

    vec3 baseLocal = inst.posScale.xyz;
    vec3 baseWorld = (parent.model * vec4(baseLocal, 1.0)).xyz;

    // 1. Spatially correlated rolling wind field in world XZ:
    //    Nearby blades sample nearly identical coordinates -> cohesive stadium waves!
    vec2 flowMacro = baseWorld.xz * macroFreq - windDir * (camera.time * windSpeed * 0.45);
    vec2 flowMeso  = baseWorld.xz * mesoFreq  - windDir * (camera.time * windSpeed * 1.15);

    float macroGust = noise2(flowMacro);
    // Sharpen gusts slightly so distinct sweeping wind bands travel across the meadow
    macroGust = smoothstep(0.18, 0.92, macroGust);

    float mesoWave = noise2(flowMeso + vec2(3.7, 1.9));
    // Slight lateral cross-wind swirl so wind waves aren't rigidly 1D
    vec2 windPerp = vec2(-windDir.y, windDir.x);
    float swirl = (noise2(flowMacro * 1.4 + vec2(11.3, 5.1)) - 0.5) * 0.55;
    vec2 localWindDir = normalize(windDir + windPerp * swirl);

    // Individual tip micro-flutter (small, high-frequency, strongest at tip)
    float microFlutter = sin(camera.time * (4.2 + 1.8 * fract(phase * 3.17)) + phase * 6.2831853)
                       * microAmp * (0.35 + 0.65 * macroGust);

    float combinedGust = clamp(macroGust * 0.72 + mesoWave * 0.28, 0.0, 1.0);

    // 2. Build blade in local space with subtle view-dependent edge-on thickening
    float cYaw = cos(yaw);
    float sYaw = sin(yaw);
    vec2 bladeForward = vec2(-sYaw, cYaw);
    vec2 bladeRight   = vec2(cYaw, sYaw);

    vec3 toCam = normalize(camera.camPos.xyz - baseWorld);
    float edgeOn = 1.0 - abs(dot(bladeForward, normalize(toCam.xz + vec2(1e-4))));
    // Gently widen surviving blades when distant chunks are thinned by multi_mesh_cull.comp
    vec4 cullState = cullStates.values[gl_DrawID];
    float thinWidthBoost = (cullState.y > 1.01) ? clamp(sqrt(cullState.y), 1.0, 1.75) : 1.0;
    float effectiveWidth = widthScale * thinWidthBoost * (1.0 + 0.35 * edgeOn * (1.0 - 0.5 * h));

    vec3 localP = vec3(inPosition.x * effectiveWidth, inPosition.y * heightScale, inPosition.z * effectiveWidth);
    vec3 localN = normalize(inNormal);

    // Rotate cross-section by blade's individual yaw
    vec3 p = vec3(localP.x * cYaw - localP.z * sYaw, localP.y, localP.x * sYaw + localP.z * cYaw);
    vec3 n = vec3(localN.x * cYaw - localN.z * sYaw, localN.y, localN.x * sYaw + localN.z * cYaw);

    // 3. Arc-length-preserving cantilever bend:
    //    First apply the blade's natural organic droop along its own facing direction.
    float droopTheta = naturalArch * (h * h) * 0.85;
    bendAlongDir(p, n, bladeForward, droopTheta);

    //    Then apply the correlated wind gust bend along the local wind vector.
    //    Cantilever beam deflection scales ~ h^1.65..h^2, clamped to avoid folding under ground.
    float windTheta = (windStrength * (0.25 + 1.15 * combinedGust) / stiffness) * pow(h, 1.65)
                    + microFlutter * (h * h * h);
    windTheta = clamp(windTheta, -0.35, 1.28);
    bendAlongDir(p, n, localWindDir, windTheta);

    // 4. Interactive character / entity trampling (up to 4 nearest tramplers in params[2..5]):
    //    params[2..5] = vec4(worldPos.xyz, radius), params[6].x = trampleStrength
    float trampleStrength = (mp.params[6].x > 0.0) ? mp.params[6].x : 1.15;
    for (int ti = 2; ti <= 5; ++ti) {
        vec4 tr = mp.params[ti];
        if (tr.w <= 0.001) continue;
        vec3 delta = baseWorld - tr.xyz;
        // Consider both horizontal radius and vertical proximity (so high-flying objects don't flatten grass)
        float distXZ = length(delta.xz);
        float distY  = abs(delta.y);
        if (distXZ < tr.w && distY < tr.w * 1.4) {
            float falloff = 1.0 - smoothstep(0.0, tr.w, distXZ);
            float yFalloff = 1.0 - smoothstep(tr.w * 0.4, tr.w * 1.4, distY);
            float push = falloff * falloff * yFalloff * trampleStrength;
            vec2 pushDir = (distXZ > 1e-4) ? (delta.xz / distXZ) : bladeForward;
            float trampleTheta = clamp(push * 1.38 * pow(h, 1.35), 0.0, 1.42);
            bendAlongDir(p, n, pushDir, trampleTheta);
        }
    }

    vec4 worldPosition = parent.model * vec4(baseLocal + p, 1.0);
    gl_Position = camera.viewProjection * worldPosition;

    // Slight upward normal bias near the root blends seamlessly into the terrain
    vec3 worldN = normalize((parent.normal * vec4(n, 0.0)).xyz);
    outWorldNormal = normalize(mix(vec3(0.0, 1.0, 0.0), worldN, 0.35 + 0.65 * h));
    outColor = inColor.rgb * inst.colorAoType.rgb;
    outHeight01 = h;
    outRootAo = inst.colorAoType.w;
    outWorldPos = worldPosition.xyz;
    outGust = combinedGust;
    outMidrib = 1.0 - abs(inTexCoord.x * 2.0 - 1.0); // 1 along central midrib, 0 at edges
}
