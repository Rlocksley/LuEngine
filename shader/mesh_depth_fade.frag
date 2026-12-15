#version 460
#include "lod_common.glsl"

layout(location = 0) flat in float inLodFade;

void main() {
    if (lodShouldDiscardCrossFade(gl_FragCoord.xy, inLodFade)) {
        discard;
    }
}
