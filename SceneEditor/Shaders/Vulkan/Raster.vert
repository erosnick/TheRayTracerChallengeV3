#version 450
#extension GL_GOOGLE_include_directive : require

#include "RasterData.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 0) out vec3 vWorldPosition;
layout(location = 1) out vec3 vWorldNormal;

void main()
{
    vec4 worldPosition = drawData.model * vec4(aPosition, 1.0);
    vWorldPosition = worldPosition.xyz;
    vWorldNormal = mat3(transpose(inverse(drawData.model))) * aNormal;
    gl_Position = drawData.viewProjection * worldPosition;
}
