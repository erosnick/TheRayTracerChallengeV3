#version 450 core
in vec3 vWorldPosition;
uniform vec3 uLight;
uniform float uShadowFar;

void main()
{
    // 六个面统一保存归一化灯光距离，主 Pass 使用同一距离比较。
    gl_FragDepth = length(vWorldPosition - uLight) / uShadowFar;
}
