#version 460

layout(location = 0) in vec3 inWorldNormal;
layout(location = 1) in vec4 inColor;
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) flat in vec4 inMaterialAlbedo;
layout(location = 4) flat in vec4 inMaterialAmbient;
layout(location = 5) in vec3 inWorldPos;
layout(location = 6) flat in vec4 inMaterialEmission;

layout(location = 0) out vec4 outAccum;
layout(location = 1) out float outRevealage;

struct Light {
    vec4 position;
    vec4 direction;
    vec4 color;
    vec4 params;
};

layout(set = 0, binding = 0) uniform CameraBuffer {
    vec4 frustumPlanes[6];
    mat4 projection;       // Projection matrix
    mat4 view;             // View matrix (world -> view)
    mat4 viewProjection;
    mat4 inverseProjection;// Inverse of projection
    vec4 camPos;
    vec4 camDir;
    vec2 screenSize;       // Width, height in pixels
    float nearClip;        // Near plane distance
    float farClip;         // Far plane distance
    float deltaTime;
    float time;
} camera;

vec3 calculateDirectionalLight(Light light, vec3 normal, vec3 viewDirection) {
    vec3 lightDirection = normalize(-light.direction.xyz);
    float normalLight = max(dot(normal, lightDirection), 0.0);
    vec3 diffuse = normalLight * light.color.rgb * light.color.a;
    vec3 halfwayDirection = normalize(lightDirection + viewDirection);
    float normalHalfway = max(dot(normal, halfwayDirection), 0.0);
    vec3 specular = pow(normalHalfway, 32.0) * light.color.rgb * light.color.a * 0.18;
    return diffuse + specular;
}

void main() {
    Light light;
    light.direction = vec4(-1.0, -1.0, -1.0, 1.0);
    light.color = vec4(1.0, 1.0, 1.0, 0.85);

    vec3 normal = normalize(inWorldNormal);
    vec3 viewDirection = normalize(camera.camPos.xyz - inWorldPos);
    vec3 lighting = inMaterialAmbient.xyz + calculateDirectionalLight(light, normal, viewDirection);

    vec3 litColor = inColor.rgb * inMaterialAlbedo.rgb * lighting;
    vec3 finalColor = litColor + inMaterialEmission.rgb;

    float alpha = clamp(inColor.a * inMaterialAlbedo.a, 0.0, 1.0);
    float viewZ = abs((camera.view * vec4(inWorldPos, 1.0)).z);
    float weight = alpha * max(
        1e-2,
        min(1e3, 10.0 / (1e-5 + pow(viewZ / 5.0, 2.0) + pow(viewZ / 200.0, 6.0)))
    );
    outAccum = vec4(finalColor * alpha, alpha) * weight;
    outRevealage = alpha;
}
