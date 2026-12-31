#version 450 core
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProjection;
uniform bool uSkyPass;
uniform mat4 uInverseViewProjection;
uniform vec3 uEye;
out vec3 vNormal;
out vec3 vWorldPosition;
void main()
{
    if (uSkyPass)
    {
        const vec2 points[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
        const vec2 ndc = points[gl_VertexID];
        const vec4 world = uInverseViewProjection * vec4(ndc, 1.0, 1.0);
        // 先插值相机射线，再在片元中归一化，保持透视方向。
        vWorldPosition = world.xyz / world.w - uEye;
        vNormal = vec3(0.0, 1.0, 0.0);
        gl_Position = vec4(ndc, 1.0, 1.0);
        return;
    }

    vec4 worldPosition = uModel * vec4(aPosition, 1.0);
    vWorldPosition = worldPosition.xyz;
    vNormal = mat3(transpose(inverse(uModel))) * aNormal;
    gl_Position = uProjection * uView * worldPosition;
}
