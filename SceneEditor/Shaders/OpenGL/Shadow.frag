#version 450 core
in vec3 vWorldPosition;
uniform vec3 uLight;
uniform float uShadowFar;
uniform bool uDirectional;

void main()
{
    // 方向光使用正交深度。点光源和聚光灯使用归一化径向深度。
    gl_FragDepth = uDirectional ? gl_FragCoord.z : length(vWorldPosition - uLight) / uShadowFar;
}
