#version 450
#extension GL_GOOGLE_include_directive : require

#include "RasterData.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 0) out vec3 vWorldPosition;
layout(location = 1) out vec3 vWorldNormal;

void main()
{
    if (drawData.flags.y > 0.5)
    {
        const vec2 points[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
        const vec2 ndc = points[gl_VertexIndex];
        vec4 world = drawData.inverseViewProjection * vec4(ndc, 1.0, 1.0);
        vWorldPosition = world.xyz / world.w - drawData.eye.xyz;
        vWorldNormal = vec3(0.0, 1.0, 0.0);
        gl_Position = vec4(ndc, 1.0, 1.0);
        return;
    }

    vec4 worldPosition = drawData.model * vec4(aPosition, 1.0);
    vWorldPosition = worldPosition.xyz;
    vWorldNormal = mat3(transpose(inverse(drawData.model))) * aNormal;
    gl_Position = drawData.viewProjection * worldPosition;
}
