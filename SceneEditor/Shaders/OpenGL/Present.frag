#version 450 core

layout(location = 0) in vec2 vUv;
layout(binding = 0) uniform sampler2D uImage;
layout(location = 0) out vec4 oColor;

void main()
{
    oColor = texture(uImage, vUv);
}
