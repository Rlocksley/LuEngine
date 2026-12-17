#version 460
#extension GL_EXT_nonuniform_qualifier : require

layout(location = 0) in vec2 inTexCoord;
layout(location = 1) flat in uint inAlbedoTexId;
layout(location = 2) flat in float inAlphaMult;

layout(set = 0, binding = 4) uniform sampler2D textureArray[];

void main() {
    float alpha = inAlphaMult;
    if (inAlbedoTexId != 0xFFFFFFFFu) {
        alpha *= texture(textureArray[nonuniformEXT(inAlbedoTexId)], inTexCoord).a;
    }
    if (alpha < 0.45) {
        discard;
    }
}
