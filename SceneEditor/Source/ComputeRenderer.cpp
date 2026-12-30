#include "ComputeRenderer.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

namespace scene_editor
{
    namespace
    {
        constexpr GLuint kObjectBinding = 0;
        constexpr GLuint kTriangleBinding = 1;
        constexpr GLuint kImageBinding = 0;
        constexpr int kSphere = 0;
        constexpr int kPlane = 1;
        constexpr int kCube = 2;
        constexpr int kMesh = 3;
        constexpr float kSphereHalfExtent = 1.0f;
        constexpr float kPlaneHalfExtent = 0.5f;
        constexpr char kComputeSource[] = R"(
#version 450 core
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(rgba8, binding = 0) writeonly uniform image2D uOutput;

struct ObjectData
{
    mat4 inverseModel;
    mat4 normalModel;
    mat4 inversePattern;
    mat4 gradientTransform;
    vec4 color;
    vec4 material;
    vec4 pbr;
    vec4 patternA;
    vec4 patternB;
    vec4 gradient;
    vec4 perlin;
    vec4 optical;
    ivec4 type;
};

struct TriangleData
{
    vec4 a;
    vec4 b;
    vec4 c;
};

layout(std430, binding = 0) readonly buffer SceneObjects
{
    ObjectData objects[];
};
layout(std430, binding = 1) readonly buffer SceneTriangles
{
    TriangleData triangles[];
};

uniform ivec2 uResolution;
uniform vec3 uCameraPosition;
uniform vec3 uForward;
uniform vec3 uRight;
uniform vec3 uUp;
uniform float uHalfWidth;
uniform float uHalfHeight;
uniform vec3 uLightPosition;
uniform vec3 uLightIntensity;
uniform vec3 uBackgroundColor;
uniform int uObjectCount;

const int kSphere = 0;
const int kPlane = 1;
const int kCube = 2;
const int kMesh = 3;
const int kStripe = 1;
const int kGradient = 2;
const int kRing = 3;
const int kCheckers = 4;
const float kRayEpsilon = 0.0001;
const float kGamma = 2.2;
const int kMaxShadowLayers = 16;
const int kPermutation[256] = int[256](151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,
    140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,247,120,234,75,0,26,197,62,
    94,252,219,203,117,35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,168,
    68,175,74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,133,
    230,220,105,92,41,55,46,245,40,244,102,143,54,65,25,63,161,1,216,80,73,209,
    76,132,187,208,89,18,169,200,196,135,130,116,188,159,86,164,100,109,198,173,
    186,3,64,52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,207,206,
    59,227,47,16,58,17,182,189,28,42,223,183,170,213,119,248,152,2,44,154,163,
    70,221,153,101,155,167,43,172,9,129,22,39,253,19,98,108,110,79,113,224,232,
    178,185,112,104,218,246,97,228,251,34,242,193,238,210,144,12,191,179,162,241,
    81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,184,84,204,176,
    115,121,50,45,127,4,150,254,138,236,205,93,222,114,67,29,24,72,243,141,128,
    195,78,66,215,61,156,180);
float perlinFade(float t) { return t*t*t*(t*(t*6.0-15.0)+10.0); }
float perlinGradient(int h, vec3 d)
{
    int n = h & 15;
    float u = n < 8 ? d.x : d.y;
    float v = n < 4 ? d.y : (n == 12 || n == 14 ? d.x : d.z);
    return ((n & 1) != 0 ? -u : u) + ((n & 2) != 0 ? -v : v);
}
float perlinNoise(vec3 p)
{
    ivec3 c = ivec3(floor(p)); vec3 d = fract(p);
    vec3 f = vec3(perlinFade(d.x), perlinFade(d.y), perlinFade(d.z));
    float n[2][2][2];
    for (int z=0; z<2; ++z) for (int y=0; y<2; ++y) for (int x=0; x<2; ++x)
    {
        int h = kPermutation[(kPermutation[(kPermutation[(c.x+x)&255]+c.y+y)&255]+c.z+z)&255];
        n[x][y][z] = perlinGradient(h, d-vec3(x,y,z));
    }
    float a=mix(n[0][0][0],n[1][0][0],f.x), b=mix(n[0][1][0],n[1][1][0],f.x);
    float c0=mix(n[0][0][1],n[1][0][1],f.x), d0=mix(n[0][1][1],n[1][1][1],f.x);
    return mix(mix(a,b,f.y),mix(c0,d0,f.y),f.z);
}
vec3 perlinPoint(vec3 p, vec4 settings)
{
    if (settings.x < 0.5 || settings.y == 0.0) return p;
    vec3 s=p*settings.z;
    return p+vec3(perlinNoise(s),perlinNoise(s+vec3(0,0,151)),
        perlinNoise(s+vec3(0,0,160)))*settings.y;
}

struct Hit
{
    float distance;
    vec3 position;
    vec3 normal;
    int objectIndex;
};

vec3 patternAt(ObjectData object, vec3 worldPosition)
{
    vec3 objectPosition = (object.inverseModel * vec4(worldPosition, 1.0)).xyz;
    if (object.type.x == kPlane)
    {
        // Reconstructed plane hits can cross y=0 by a few ulps and flip checker parity.
        objectPosition.y = 0.0;
    }
    vec3 point = (object.inversePattern * vec4(objectPosition, 1.0)).xyz;
    if (object.type.x == kPlane)
    {
        point.y = 0.0;
    }
    point = perlinPoint(point, object.perlin);
    if (object.type.y == kStripe)
    {
        return mod(floor(point.x), 2.0) == 0.0 ? object.patternA.rgb : object.patternB.rgb;
    }
    if (object.type.y == kGradient)
    {
        vec3 objectPoint = (object.inverseModel * vec4(worldPosition, 1.0)).xyz;
        vec4 gradientPoint = object.gradientTransform
            * vec4(objectPoint + vec3(object.gradient.x, 0.0, 0.0), 1.0);
        gradientPoint.xyz = perlinPoint(gradientPoint.xyz, object.perlin);
        return mix(object.patternA.rgb, object.patternB.rgb,
            fract(gradientPoint.x * object.gradient.y));
    }
    if (object.type.y == kRing)
    {
        float radius = length(point.xz);
        return mod(floor(radius), 2.0) == 0.0 ? object.patternA.rgb : object.patternB.rgb;
    }
    float cell = floor(point.x) + floor(point.y) + floor(point.z);
    return mod(cell, 2.0) == 0.0 ? object.patternA.rgb : object.patternB.rgb;
}

bool cubeInterval(vec3 origin, vec3 direction, out float entry, out float exitDistance)
{
    const float extent = 1.0;
    const float rayLimit = 1e30;
    entry = -rayLimit;
    exitDistance = rayLimit;
    for (int axis = 0; axis < 3; ++axis)
    {
        const float start = origin[axis];
        const float step = direction[axis];

        // 平行时只判断起点是否落在这一轴的范围内，避免除以零。
        if (step == 0.0)
        {
            if (abs(start) > extent)
            {
                return false;
            }
            continue;
        }

        const float first = (-extent - start) / step;
        const float second = (extent - start) / step;
        entry = max(entry, min(first, second));
        exitDistance = min(exitDistance, max(first, second));
        if (entry > exitDistance)
        {
            return false;
        }
    }
    return true;
}

bool findHit(vec3 origin, vec3 direction, float maxDistance, out Hit closest)
{
    bool found = false;
    closest.distance = maxDistance;
    closest.objectIndex = -1;

    for (int i = 0; i < uObjectCount; ++i)
    {
        ObjectData object = objects[i];
        vec3 localOrigin = (object.inverseModel * vec4(origin, 1.0)).xyz;
        vec3 localDirection = (object.inverseModel * vec4(direction, 0.0)).xyz;
        float distance = -1.0;
        vec3 localNormal = vec3(0.0, 1.0, 0.0);

        if (object.type.x == kSphere)
        {
            float a = dot(localDirection, localDirection);
            float halfB = dot(localOrigin, localDirection);
            float c = dot(localOrigin, localOrigin) - 1.0;
            float discriminant = halfB * halfB - a * c;
            if (a > 0.0 && discriminant >= 0.0)
            {
                float root = sqrt(discriminant);
                float nearDistance = (-halfB - root) / a;
                float farDistance = (-halfB + root) / a;
                distance = nearDistance > kRayEpsilon ? nearDistance : farDistance;
                vec3 localPosition = localOrigin + localDirection * distance;
                localNormal = normalize(localPosition);
            }
        }
        else if (object.type.x == kPlane && abs(localDirection.y) > kRayEpsilon)
        {
            distance = -localOrigin.y / localDirection.y;
            vec3 localPosition = localOrigin + localDirection * distance;
            if (abs(localPosition.x) > 0.5 || abs(localPosition.z) > 0.5)
            {
                distance = -1.0;
            }
        }
        else if (object.type.x == kCube)
        {
            float nearDistance;
            float farDistance;
            if (cubeInterval(localOrigin, localDirection, nearDistance, farDistance))
            {
                distance = nearDistance > kRayEpsilon ? nearDistance : farDistance;
                vec3 localPosition = localOrigin + localDirection * distance;
                vec3 absolutePosition = abs(localPosition);
                if (absolutePosition.x >= absolutePosition.y
                    && absolutePosition.x >= absolutePosition.z)
                {
                    localNormal = vec3(sign(localPosition.x), 0.0, 0.0);
                }
                else if (absolutePosition.y >= absolutePosition.z)
                {
                    localNormal = vec3(0.0, sign(localPosition.y), 0.0);
                }
                else
                {
                    localNormal = vec3(0.0, 0.0, sign(localPosition.z));
                }
            }
        }
        else if (object.type.x == kMesh)
        {
            for (int triangleIndex = object.type.z;
                 triangleIndex < object.type.z + object.type.w; ++triangleIndex)
            {
                TriangleData triangle = triangles[triangleIndex];
                vec3 edge1 = triangle.b.xyz - triangle.a.xyz;
                vec3 edge2 = triangle.c.xyz - triangle.a.xyz;
                vec3 directionCross = cross(localDirection, edge2);
                float determinant = dot(edge1, directionCross);
                if (abs(determinant) <= kRayEpsilon)
                {
                    continue;
                }
                float inverse = 1.0 / determinant;
                vec3 delta = localOrigin - triangle.a.xyz;
                float u = inverse * dot(delta, directionCross);
                if (u < 0.0 || u > 1.0)
                {
                    continue;
                }
                vec3 originCross = cross(delta, edge1);
                float v = inverse * dot(localDirection, originCross);
                if (v < 0.0 || u + v > 1.0)
                {
                    continue;
                }
                float candidate = inverse * dot(edge2, originCross);
                if (candidate > kRayEpsilon
                    && (distance <= kRayEpsilon || candidate < distance))
                {
                    distance = candidate;
                    localNormal = normalize(cross(edge1, edge2));
                }
            }
        }

        if (distance <= kRayEpsilon || distance >= closest.distance)
        {
            continue;
        }

        closest.distance = distance;
        closest.position = origin + direction * distance;
        closest.normal = normalize(mat3(object.normalModel) * localNormal);
        if (dot(closest.normal, direction) > 0.0)
        {
            closest.normal = -closest.normal;
        }
        closest.objectIndex = i;
        found = true;
    }

    return found;
}

float lightVisibility(vec3 point, vec3 normal, vec3 direction, float maxDistance)
{
    float visibility = 1.0;
    vec3 origin = point + normal * kRayEpsilon;
    float remaining = maxDistance;
    for (int layer = 0; layer < kMaxShadowLayers && remaining > kRayEpsilon; ++layer)
    {
        Hit blocker;
        if (!findHit(origin, direction, remaining, blocker))
        {
            break;
        }

        visibility *= clamp(objects[blocker.objectIndex].optical.y, 0.0, 1.0);
        if (visibility <= 0.0)
        {
            return 0.0;
        }

        const float advance = blocker.distance + kRayEpsilon;
        origin += direction * advance;
        remaining -= advance;
    }
    return visibility;
}

vec3 fresnelSchlick(float viewDotHalf, vec3 f0)
{
    return f0 + (vec3(1.0) - f0) * pow(1.0 - viewDotHalf, 5.0);
}

vec3 pbrColor(ObjectData object, vec3 baseColor, vec3 normal, vec3 eye,
    vec3 light, float visibility)
{
    // 命中点、法线和光照方向均在世界空间。pbr.x 是开关，y/z 是 metallic/roughness。
    const float pi = 3.14159265358979323846;
    const float metallic = clamp(object.pbr.y, 0.0, 1.0);
    const float roughness = clamp(object.pbr.z, 0.04, 1.0);
    const float normalDotView = max(dot(normal, eye), 0.0);
    const float normalDotLight = max(dot(normal, light), 0.0);
    vec3 result = baseColor * uLightIntensity * object.material.x;
    if (normalDotLight <= 0.0 || visibility <= 0.0)
    {
        return result;
    }

    const vec3 halfVector = normalize(eye + light);
    const float normalDotHalf = max(dot(normal, halfVector), 0.0);
    const float viewDotHalf = max(dot(eye, halfVector), 0.0);
    const vec3 f0 = mix(vec3(0.04), baseColor, metallic);
    const vec3 fresnel = fresnelSchlick(viewDotHalf, f0);
    const vec3 diffuseWeight = (vec3(1.0) - fresnel) * (1.0 - metallic);
    const vec3 diffuse = diffuseWeight * baseColor / pi;
    const float alpha = roughness * roughness;
    const float alphaSquared = alpha * alpha;
    const float denominator = normalDotHalf * normalDotHalf
        * (alphaSquared - 1.0) + 1.0;
    const float distribution = alphaSquared / (pi * denominator * denominator);
    const float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    const float viewGeometry = normalDotView / (normalDotView * (1.0 - k) + k);
    const float lightGeometry = normalDotLight / (normalDotLight * (1.0 - k) + k);
    const vec3 specular = fresnel * distribution * viewGeometry * lightGeometry
        / max(4.0 * normalDotView * normalDotLight, 0.000001);
    return result + (diffuse + specular) * uLightIntensity
        * normalDotLight * visibility;
}

vec3 shade(Hit hit, vec3 rayDirection)
{
    ObjectData object = objects[hit.objectIndex];
    vec3 baseColor = object.type.y == 0 ? object.color.rgb : patternAt(object, hit.position);
    vec3 effectiveColor = baseColor * uLightIntensity;
    vec3 color = effectiveColor * object.material.x;
    vec3 toLight = uLightPosition - hit.position;
    float lightDistance = length(toLight);
    if (lightDistance > kRayEpsilon)
    {
        vec3 lightDirection = toLight / lightDistance;
        float diffuseFactor = dot(hit.normal, lightDirection);
        if (diffuseFactor > 0.0)
        {
            float visibility = lightVisibility(hit.position, hit.normal, lightDirection, lightDistance);
            vec3 eye = -rayDirection;
            vec3 reflectedLight = reflect(-lightDirection, hit.normal);
            float specularFactor = pow(max(dot(reflectedLight, eye), 0.0),
                max(object.material.w, 0.001));
            if (object.pbr.x > 0.5)
            {
                color = pbrColor(object, baseColor, hit.normal, eye,
                    lightDirection, visibility);
            }
            else
            {
                color += effectiveColor * object.material.y * diffuseFactor * visibility;
                color += uLightIntensity * object.material.z * specularFactor * visibility;
            }
        }
    }

    return color;
}

struct Path
{
    vec3 origin;
    vec3 direction;
    vec3 throughput;
    float ior;
    int depth;
};

float schlick(float cosine, float etaI, float etaT)
{
    float ratio = etaI / etaT;
    float sineSquared = ratio * ratio * (1.0 - cosine * cosine);
    if (sineSquared > 1.0)
    {
        return 1.0;
    }

    float cosineT = sqrt(1.0 - sineSquared);
    cosine = etaI > etaT ? cosineT : cosine;
    float normalReflectance = (etaI - etaT) / (etaI + etaT);
    normalReflectance *= normalReflectance;
    return normalReflectance + (1.0 - normalReflectance) * pow(1.0 - cosine, 5.0);
}

void main()
{
    ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(pixel, uResolution)))
    {
        return;
    }

    vec2 screen = (vec2(pixel) + 0.5) / vec2(uResolution) * 2.0 - 1.0;
    vec3 direction = normalize(uForward
        + uRight * screen.x * uHalfWidth
        + uUp * screen.y * uHalfHeight);
    const int kMaxDepth = 5;
    const int kMaxPaths = 64;
    Path paths[kMaxPaths];
    int pathCount = 1;
    paths[0] = Path(uCameraPosition, direction, vec3(1.0), 1.0, 0);
    vec3 color = vec3(0.0);

    while (pathCount > 0)
    {
        Path path = paths[--pathCount];
        Hit hit;
        if (!findHit(path.origin, path.direction, 1e30, hit))
        {
            color += path.throughput * uBackgroundColor;
            continue;
        }

        const ObjectData object = objects[hit.objectIndex];

        float reflectionWeight = object.optical.x;
        float refractionWeight = object.optical.y;
        float etaI = path.ior;
        float etaT = 1.0;
        if (abs(path.ior - object.optical.z) > 0.0001)
        {
            etaT = object.optical.z;
        }

        float cosineI = clamp(dot(-path.direction, hit.normal), 0.0, 1.0);
        if (reflectionWeight > 0.0 && refractionWeight > 0.0)
        {
            float reflectance = schlick(cosineI, etaI, etaT);
            reflectionWeight *= reflectance;
            refractionWeight *= 1.0 - reflectance;
        }

        // 和 CPU、DXR 一样预留反射与透射的权重。
        const float surfaceWeight = object.pbr.x > 0.5
            ? max(0.0, 1.0 - reflectionWeight - refractionWeight) : 1.0;
        color += path.throughput * shade(hit, path.direction) * surfaceWeight;
        if (path.depth >= kMaxDepth)
        {
            continue;
        }

        if (reflectionWeight > 0.0 && pathCount < kMaxPaths)
        {
            paths[pathCount++] = Path(
                hit.position + hit.normal * kRayEpsilon,
                normalize(reflect(path.direction, hit.normal)),
                path.throughput * reflectionWeight, path.ior, path.depth + 1);
        }

        if (refractionWeight > 0.0 && pathCount < kMaxPaths)
        {
            float ratio = etaI / etaT;
            float sineSquaredT = ratio * ratio * (1.0 - cosineI * cosineI);
            if (sineSquaredT <= 1.0)
            {
                float cosineT = sqrt(1.0 - sineSquaredT);
                vec3 refractionDirection = path.direction * ratio
                    + hit.normal * (ratio * cosineI - cosineT);
                paths[pathCount++] = Path(
                    hit.position - hit.normal * kRayEpsilon,
                    normalize(refractionDirection),
                    path.throughput * refractionWeight, etaT, path.depth + 1);
            }
        }
    }
    color = pow(clamp(color, 0.0, 1.0), vec3(1.0 / kGamma));
    imageStore(uOutput, pixel, vec4(color, 1.0));
}
)";
    }

    bool ComputeRenderer::Init(std::string& error)
    {
        if (!CreateProgram(error))
        {
            Shutdown();
            return false;
        }

        glGenBuffers(1, &objectBuffer_);
        glGenBuffers(1, &triangleBuffer_);
        return true;
    }

    void ComputeRenderer::Shutdown()
    {
        if (output_ != 0)
        {
            glDeleteTextures(1, &output_);
            output_ = 0;
        }
        if (objectBuffer_ != 0)
        {
            glDeleteBuffers(1, &objectBuffer_);
            objectBuffer_ = 0;
        }
        if (triangleBuffer_ != 0)
        {
            glDeleteBuffers(1, &triangleBuffer_);
            triangleBuffer_ = 0;
        }
        if (program_ != 0)
        {
            glDeleteProgram(program_);
            program_ = 0;
        }
        width_ = 0;
        height_ = 0;
    }

    void ComputeRenderer::Resize(int width, int height)
    {
        if (width <= 0 || height <= 0 || (width == width_ && height == height_))
        {
            return;
        }

        if (output_ == 0)
        {
            glGenTextures(1, &output_);
        }
        glBindTexture(GL_TEXTURE_2D, output_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        width_ = width;
        height_ = height;
    }

    void ComputeRenderer::Render(const Scene& scene, const Camera& camera)
    {
        if (program_ == 0 || output_ == 0 || width_ <= 0 || height_ <= 0)
        {
            return;
        }

        std::vector<GpuObject> objects;
        std::vector<GpuTriangle> triangles;
        objects.reserve(scene.Objects().size());
        for (const auto& object : scene.Objects())
        {
            if (!object.Visible())
            {
                continue;
            }

            glm::mat4 model = object.GetTransform().Matrix();
            if (object.Type() == ObjectType::Sphere)
            {
                model = glm::scale(model, glm::vec3(object.Radius()));
            }
            else if (object.Type() == ObjectType::Plane)
            {
                const auto size = object.PlaneSize();
                model = glm::scale(model, glm::vec3(size.x, 1.0f, size.y));
            }

            const int triangleOffset = static_cast<int>(triangles.size());
            if (object.Type() == ObjectType::Mesh)
            {
                for (std::size_t index = 0; index + 2 < object.MeshIndices().size(); index += 3)
                {
                    const auto read = [&](std::size_t offset)
                    {
                        return object.MeshPositions()[object.MeshIndices()[offset]];
                    };
                    triangles.push_back({glm::vec4(read(index), 1.0f),
                        glm::vec4(read(index + 1), 1.0f), glm::vec4(read(index + 2), 1.0f)});
                }
            }
            const int triangleCount = static_cast<int>(triangles.size()) - triangleOffset;

            const auto& material = object.Material();
            objects.push_back({
                glm::inverse(model),
                glm::transpose(glm::inverse(model)),
                glm::inverse(object.Material().Pattern().GetTransform().Matrix()),
                object.Material().Pattern().GetTransform().Matrix(),
                glm::vec4(material.Color(), 1.0f),
                glm::vec4(material.Ambient(), material.Diffuse(), material.Specular(), material.Shininess()),
                glm::vec4(material.PbrEnabled() ? 1.0f : 0.0f, material.Metallic(),
                    material.Roughness(), 0.0f),
                glm::vec4(material.Pattern().A(), 1.0f),
                glm::vec4(material.Pattern().B(), 1.0f),
                glm::vec4(object.Type() == ObjectType::Sphere ? kSphereHalfExtent
                    : object.Type() == ObjectType::Plane ? kPlaneHalfExtent : 1.0f,
                    std::abs(object.GetTransform().Scale().x), 0.0f, 0.0f),
                glm::vec4(material.Pattern().Noise().enabled() ? 1.0f : 0.0f,
                    material.Pattern().Noise().strength(), material.Pattern().Noise().frequency(), 0.0f),
                glm::vec4(material.Reflective(), material.Transparency(), material.RefractiveIndex(), 0.0f),
                glm::ivec4(object.Type() == ObjectType::Sphere ? kSphere
                    : object.Type() == ObjectType::Plane ? kPlane
                        : object.Type() == ObjectType::Cube ? kCube : kMesh,
                    material.Pattern().Enabled() ? static_cast<int>(material.Pattern().Type()) + 1 : 0,
                    triangleOffset, triangleCount)
            });
        }

        glBindBuffer(GL_SHADER_STORAGE_BUFFER, objectBuffer_);
        const auto bytes = static_cast<GLsizeiptr>(objects.size() * sizeof(GpuObject));
        glBufferData(GL_SHADER_STORAGE_BUFFER, bytes, objects.empty() ? nullptr : objects.data(), GL_DYNAMIC_DRAW);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, kObjectBinding, objectBuffer_);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, triangleBuffer_);
        glBufferData(GL_SHADER_STORAGE_BUFFER,
            static_cast<GLsizeiptr>(triangles.size() * sizeof(GpuTriangle)),
            triangles.empty() ? nullptr : triangles.data(), GL_DYNAMIC_DRAW);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, kTriangleBinding, triangleBuffer_);

        const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
        const float halfView = std::tan(glm::radians(camera.Fov()) * 0.5f);
        const float halfWidth = halfView * std::min(1.0f, aspect);
        const float halfHeight = halfView / std::max(1.0f, aspect);
        const glm::vec3 forward = glm::normalize(camera.Target() - camera.Position());
        const glm::vec3 right = glm::normalize(glm::cross(forward, camera.Up()));
        const glm::vec3 up = glm::normalize(glm::cross(right, forward));

        glUseProgram(program_);
        glUniform2i(resolutionLocation_, width_, height_);
        glUniform3fv(cameraLocation_, 1, &camera.Position().x);
        glUniform3fv(forwardLocation_, 1, &forward.x);
        glUniform3fv(rightLocation_, 1, &right.x);
        glUniform3fv(upLocation_, 1, &up.x);
        glUniform1f(halfWidthLocation_, halfWidth);
        glUniform1f(halfHeightLocation_, halfHeight);
        glUniform3fv(lightLocation_, 1, &scene.Light().Position().x);
        glUniform3fv(intensityLocation_, 1, &scene.Light().Intensity().x);
        glUniform3fv(backgroundLocation_, 1, kCornflowerBlue.data());
        glUniform1i(objectCountLocation_, static_cast<GLint>(objects.size()));

        glBindImageTexture(kImageBinding, output_, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA8);
        glDispatchCompute(
            static_cast<GLuint>((width_ + workGroupSize_[0] - 1) / workGroupSize_[0]),
            static_cast<GLuint>((height_ + workGroupSize_[1] - 1) / workGroupSize_[1]),
            1);
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
        glUseProgram(0);
    }

    GLuint ComputeRenderer::Texture() const
    {
        return output_;
    }

    bool ComputeRenderer::CreateProgram(std::string& error)
    {
        const GLuint shader = glCreateShader(GL_COMPUTE_SHADER);
        if (shader == 0 || !Compile(shader, error))
        {
            if (shader != 0)
            {
                glDeleteShader(shader);
            }
            return false;
        }

        program_ = glCreateProgram();
        glAttachShader(program_, shader);
        glLinkProgram(program_);
        glDeleteShader(shader);

        GLint linked = GL_FALSE;
        glGetProgramiv(program_, GL_LINK_STATUS, &linked);
        if (linked == GL_FALSE)
        {
            char log[1024]{};
            glGetProgramInfoLog(program_, sizeof(log), nullptr, log);
            error = log;
            return false;
        }

        glGetProgramiv(program_, GL_COMPUTE_WORK_GROUP_SIZE, workGroupSize_);

        resolutionLocation_ = glGetUniformLocation(program_, "uResolution");
        cameraLocation_ = glGetUniformLocation(program_, "uCameraPosition");
        forwardLocation_ = glGetUniformLocation(program_, "uForward");
        rightLocation_ = glGetUniformLocation(program_, "uRight");
        upLocation_ = glGetUniformLocation(program_, "uUp");
        halfWidthLocation_ = glGetUniformLocation(program_, "uHalfWidth");
        halfHeightLocation_ = glGetUniformLocation(program_, "uHalfHeight");
        lightLocation_ = glGetUniformLocation(program_, "uLightPosition");
        intensityLocation_ = glGetUniformLocation(program_, "uLightIntensity");
        backgroundLocation_ = glGetUniformLocation(program_, "uBackgroundColor");
        objectCountLocation_ = glGetUniformLocation(program_, "uObjectCount");
        return true;
    }

    bool ComputeRenderer::Compile(GLuint shader, std::string& error)
    {
        const GLchar* source = kComputeSource;
        glShaderSource(shader, 1, &source, nullptr);
        glCompileShader(shader);
        GLint compiled = GL_FALSE;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
        if (compiled == GL_FALSE)
        {
            char log[1024]{};
            glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
            error = log;
            return false;
        }
        return true;
    }
}
