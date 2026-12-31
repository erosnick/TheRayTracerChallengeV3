#version 460
#extension GL_EXT_ray_tracing : require
#extension GL_GOOGLE_include_directive : require
#include "RayScene.glsl"
layout(location = 0) rayPayloadInEXT Hit rayHit;
hitAttributeEXT vec3 hitNormal;
void main()
{
    rayHit.distance = gl_HitTEXT;
    rayHit.position = gl_WorldRayOriginEXT + gl_WorldRayDirectionEXT * gl_HitTEXT;
    rayHit.normal = hitNormal;
    rayHit.objectIndex = gl_PrimitiveID;
}
