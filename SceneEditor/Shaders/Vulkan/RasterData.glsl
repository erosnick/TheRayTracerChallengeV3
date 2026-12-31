layout(set = 0, binding = 0, std140) uniform DrawData
{
    mat4 viewProjection;
    mat4 inverseViewProjection;
    mat4 model;
    mat4 inverseModel;
    mat4 inversePattern;
    mat4 gradientTransform;
    mat4 reflectionProjection;
    vec4 color;
    vec4 lightPosition;
    vec4 intensity;
    vec4 material;
    vec4 pbr;
    vec4 patternA;
    vec4 patternB;
    vec4 gradient;
    vec4 perlin;
    vec4 eye;
    vec4 flags;
    vec4 clipPlane;
    vec4 optical;
    vec4 shadow;
    vec4 iblData;
    vec4 iblRotation;
    vec4 lightDirection;
    mat4 directionalShadow;
} drawData;
