#version 460
#extension GL_EXT_ray_tracing : require
#extension GL_GOOGLE_include_directive : require
#include "RayScene.glsl"
layout(location = 0) rayPayloadInEXT Hit rayHit;
void main()
{
    rayHit.objectIndex = -1;
}
