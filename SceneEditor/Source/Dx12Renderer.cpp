#include "Dx12Renderer.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

#include <d3dcompiler.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace scene_editor
{
    namespace
    {
        // 该结构与 kRayShader 中的 RayObject 保持字段顺序和 16 字节对齐。
        // 矩阵用于把世界射线变换到物体空间。material 保留 Phong 字段，
        // pbr 按 enabled/metallic/roughness/保留位布局，二者直接供 DXR 读取。
        struct RayObjectGpu
        {
            glm::mat4 model;
            glm::mat4 inverseModel;
            glm::mat4 normalModel;
            glm::vec4 color;
            glm::vec4 material;
            glm::vec4 pbr;
            glm::vec4 optical;
            glm::vec4 typeData;
            glm::mat4 inversePattern;
            glm::mat4 patternTransform;
            glm::vec4 patternA;
            glm::vec4 patternB;
            glm::vec4 patternData;
        };

        // 相机常量与 HLSL CameraData 一一对应。viewport.z 存放可见物体数量，
        // 其余字段用于生成主射线和计算直接光照。
        struct RayCameraGpu
        {
            glm::vec4 origin;
            glm::vec4 forward;
            glm::vec4 right;
            glm::vec4 up;
            glm::vec4 viewport;
            glm::vec4 light;
            glm::vec4 intensity;
            glm::vec4 background;
        };

        struct RayTriangleGpu
        {
            glm::vec4 a;
            glm::vec4 b;
            glm::vec4 c;
        };

        constexpr std::size_t kRasterBufferSize = 512;

        struct RasterConstantsGpu
        {
            glm::mat4 mvp;
            glm::mat4 model;
            glm::vec4 color;
            glm::vec4 material;
            glm::vec4 pbr;
            glm::vec4 lightPosition;
            glm::vec4 intensity;
            // eye.w 与 HLSL uEye.w 对应，1 表示辅助网格。
            glm::vec4 eye;
            glm::mat4 inversePattern;
            glm::mat4 patternTransform;
            glm::vec4 patternA;
            glm::vec4 patternB;
            glm::vec4 patternData;
        };

        constexpr char kRasterShader[] = R"(
cbuffer RootConstants : register(b0)
{
    float4x4 uMvp;
    float4x4 uModel;
    float4 uColor;
    float4 uMaterial;
    float4 uPbr;
    float4 uLightPosition;
    float4 uIntensity;
    float4 uEye;
    float4x4 uInversePattern;
    float4x4 uPatternTransform;
    float4 uPatternA;
    float4 uPatternB;
    float4 uPatternData;
};

struct VertexInput
{
    float3 position : POSITION;
    float3 normal : NORMAL;
};

struct VertexOutput
{
    float4 position : SV_POSITION;
    float3 worldPosition : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float3 objectPosition : TEXCOORD2;
};

VertexOutput VSMain(VertexInput input)
{
    // 顶点位置在裁剪空间输出，世界位置和法线传给像素着色器计算光照。
    VertexOutput output;
    float4 worldPosition = mul(uModel, float4(input.position, 1.0));
    output.position = mul(uMvp, float4(input.position, 1.0));

    // 共享相机使用 OpenGL 裁剪空间。让纹理首行对应画面底部，并将深度从 [-w,w] 映射到 [0,w]。
    output.position.y = -output.position.y;
    output.position.z = (output.position.z + output.position.w) * 0.5;

    output.worldPosition = worldPosition.xyz;
    output.normal = normalize(mul((float3x3)uModel, input.normal));
    output.objectPosition = input.position;
    return output;
}

static const int kPerlinPermutation[256] = {151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,247,120,234,75,0,26,197,62,94,252,219,203,117,35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175,74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,133,230,220,105,92,41,55,46,245,40,244,102,143,54,65,25,63,161,1,216,80,73,209,76,132,187,208,89,18,169,200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64,52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,207,206,59,227,47,16,58,17,182,189,28,42,223,183,170,213,119,248,152,2,44,154,163,70,221,153,101,155,167,43,172,9,129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104,218,246,97,228,251,34,242,193,238,210,144,12,191,179,162,241,81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,184,84,204,176,115,121,50,45,127,4,150,254,138,236,205,93,222,114,67,29,24,72,243,141,128,195,78,66,215,61,156,180};

int PerlinIndex(int value)
{
    const int wrapped = value % 256;
    return wrapped < 0 ? wrapped + 256 : wrapped;
}

int PerlinPerm(int value)
{
    return kPerlinPermutation[PerlinIndex(value)];
}

float PerlinFade(float value)
{
    return value * value * value * (value * (value * 6.0 - 15.0) + 10.0);
}

float PerlinGradient(int hash, float3 delta)
{
    const int gradient = hash & 15;
    const float u = gradient < 8 ? delta.x : delta.y;
    const float v = gradient < 4
        ? delta.y : (gradient == 12 || gradient == 14 ? delta.x : delta.z);
    return ((gradient & 1) != 0 ? -u : u)
        + ((gradient & 2) != 0 ? -v : v);
}

float PerlinNoise(float3 sampleCoord)
{
    const int3 cell = (int3)floor(sampleCoord);
    const float3 delta = sampleCoord - floor(sampleCoord);
    const float3 fade = float3(PerlinFade(delta.x), PerlinFade(delta.y),
        PerlinFade(delta.z));
    float values[2][2][2];
    for (int z = 0; z < 2; ++z)
    {
        for (int y = 0; y < 2; ++y)
        {
            for (int x = 0; x < 2; ++x)
            {
                const int hash = PerlinPerm(PerlinPerm(PerlinPerm(cell.x + x)
                    + cell.y + y) + cell.z + z);
                values[x][y][z] = PerlinGradient(hash,
                    delta - float3(x, y, z));
            }
        }
    }
    const float x00 = lerp(values[0][0][0], values[1][0][0], fade.x);
    const float x10 = lerp(values[0][1][0], values[1][1][0], fade.x);
    const float x01 = lerp(values[0][0][1], values[1][0][1], fade.x);
    const float x11 = lerp(values[0][1][1], values[1][1][1], fade.x);
    return lerp(lerp(x00, x10, fade.y), lerp(x01, x11, fade.y), fade.z);
}

float3 PerlinOffset(float3 inputCoord, float enabled, float strength, float frequency)
{
    if (enabled < 0.5 || strength == 0.0)
    {
        return inputCoord;
    }
    const float3 sampleCoord = inputCoord * frequency;
    return inputCoord + float3(PerlinNoise(sampleCoord),
        PerlinNoise(sampleCoord + float3(0.0, 0.0, 151.0)),
        PerlinNoise(sampleCoord + float3(0.0, 0.0, 160.0))) * strength;
}


float3 PatternColor(float3 objectPosition)
{
    const bool isPlane = floor(uPatternData.y / 4.0) > 0.5;
    const int patternType = (int)fmod(uPatternData.y, 4.0);
    if (isPlane)
    {
        objectPosition.y = 0.0;
    }
    float3 patternPoint = mul(uInversePattern, float4(objectPosition, 1.0)).xyz;
    if (isPlane)
    {
        patternPoint.y = 0.0;
    }
    patternPoint = PerlinOffset(patternPoint, uPatternData.z, uPatternData.w,
        uPatternB.w);

    if (patternType == 1)
    {
        return fmod(floor(patternPoint.x), 2.0) == 0.0 ? uPatternA.rgb : uPatternB.rgb;
    }
    if (patternType == 2)
    {
        const float offset = isPlane ? 0.5 : 1.0;
        float3 gradientPoint = mul(uPatternTransform,
            float4(objectPosition + float3(offset, 0.0, 0.0), 1.0)).xyz;
        gradientPoint = PerlinOffset(gradientPoint, uPatternData.z,
            uPatternData.w, uPatternB.w);
        return lerp(uPatternA.rgb, uPatternB.rgb,
            frac(gradientPoint.x * uPatternA.w));
    }
    if (patternType == 3)
    {
        const float radius = length(patternPoint.xz);
        return fmod(floor(radius), 2.0) == 0.0 ? uPatternA.rgb : uPatternB.rgb;
    }
    const float cell = floor(patternPoint.x) + floor(patternPoint.y)
        + floor(patternPoint.z);
    return fmod(cell, 2.0) == 0.0 ? uPatternA.rgb : uPatternB.rgb;
}

float3 FresnelSchlick(float viewDotHalf, float3 f0)
{
    return f0 + (1.0 - f0) * pow(1.0 - viewDotHalf, 5.0);
}

float3 PbrColor(float3 baseColor, float3 normal, float3 eye, float3 light)
{
    // 光栅路径在像素着色器中计算世界空间直接光，uPbr 按 enabled/metallic/roughness 读取。
    const float pi = 3.14159265358979323846;
    const float metallic = saturate(uPbr.y);
    const float roughness = clamp(uPbr.z, 0.04, 1.0);
    const float normalDotView = max(dot(normal, eye), 0.0);
    const float normalDotLight = max(dot(normal, light), 0.0);
    if (normalDotLight <= 0.0)
    {
        return baseColor * uMaterial.x;
    }

    const float3 halfVector = normalize(eye + light);
    const float normalDotHalf = max(dot(normal, halfVector), 0.0);
    const float viewDotHalf = max(dot(eye, halfVector), 0.0);
    const float3 f0 = lerp(float3(0.04, 0.04, 0.04), baseColor, metallic);
    const float3 fresnel = FresnelSchlick(viewDotHalf, f0);
    const float3 diffuseWeight = (1.0 - fresnel) * (1.0 - metallic);
    const float3 diffuse = diffuseWeight * baseColor / pi;
    const float alpha = roughness * roughness;
    const float alphaSquared = alpha * alpha;
    const float denominator = normalDotHalf * normalDotHalf
        * (alphaSquared - 1.0) + 1.0;
    const float distribution = alphaSquared / (pi * denominator * denominator);
    const float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    const float viewGeometry = normalDotView / (normalDotView * (1.0 - k) + k);
    const float lightGeometry = normalDotLight / (normalDotLight * (1.0 - k) + k);
    const float3 specular = fresnel * distribution * viewGeometry * lightGeometry
        / max(4.0 * normalDotView * normalDotLight, 0.000001);
    return baseColor * uMaterial.x + (diffuse + specular) * normalDotLight;
}

float3 GridColor(float3 worldPosition)
{
    // 世界 XZ 平面每单位一格，导数控制像素线宽，与 OpenGL 一致。
    float2 p = worldPosition.xz;
    float2 pixel = max(fwidth(p), float2(0.0001, 0.0001));
    float2 edge = abs(frac(p + 0.5) - 0.5) / pixel;
    float gridLine = 1.0 - smoothstep(0.0, 1.0, min(edge.x, edge.y));
    float3 grid = float3(0.24, 0.29, 0.35) * gridLine;
    grid = lerp(grid, float3(0.65, 0.26, 0.24), 1.0 - smoothstep(0.0, 1.4, abs(p.y) / pixel.y));
    grid = lerp(grid, float3(0.23, 0.43, 0.78), 1.0 - smoothstep(0.0, 1.4, abs(p.x) / pixel.x));
    float fade = 1.0 - smoothstep(4.0, 28.0, distance(uEye.xyz, worldPosition));
    return lerp(uColor.rgb, grid, gridLine * fade * 0.58);
}

float4 PSMain(VertexOutput input) : SV_TARGET
{
    if (uEye.w > 0.5)
    {
        // 网格颜色已处于显示空间，无需再做材质光照或伽马编码。
        return float4(GridColor(input.worldPosition), 1.0);
    }

    // DX12 光栅后端复用编辑器材质参数，并在输出前做一次伽马校正。
    float3 normal = normalize(input.normal);
    float3 eye = normalize(uEye.xyz - input.worldPosition);
    normal = dot(normal, eye) < 0.0 ? -normal : normal;
    float3 light = normalize(uLightPosition.xyz - input.worldPosition);
    float diffuse = max(dot(normal, light), 0.0);
    float3 reflected = reflect(-light, normal);
    float specular = pow(max(dot(reflected, eye), 0.0), max(uMaterial.w, 0.001));
    const bool patternEnabled = uPatternData.x > 0.5;
    const bool selected = uColor.w > 0.5;
    const float3 baseColor = patternEnabled ? PatternColor(input.objectPosition) : uColor.rgb;
    float3 color = uPbr.x > 0.5
        ? PbrColor(baseColor, normal, eye, light)
        : baseColor * (uMaterial.x + uMaterial.y * diffuse);
    if (uPbr.x <= 0.5 && diffuse > 0.0)
    {
        color += uMaterial.z * specular;
    }
    color *= uIntensity.rgb;
    color = pow(saturate(color), 1.0 / 2.2);

    // 与 OpenGL 视口一致，在伽马校正后叠加选中高亮。
    if (selected)
    {
        const float3 highlight = float3(1.0, 0.69, 0.15);
        const float rim = 1.0 - smoothstep(0.0, 0.32, dot(eye, normal));
        color = lerp(color, highlight, lerp(0.27, 1.0, rim));
    }
    return float4(color, 1.0);
}
)";

        // 第一版 DXR 使用覆盖场景的保守 AABB。
        // 命中着色器从结构化缓冲区读取对象，并执行球体或有限平面求交，
        // 因此场景数据格式不依赖加速结构的几何布局。
        constexpr char kRayShader[] = R"(
struct RayObject
{
    float4x4 model;
    float4x4 inverseModel;
    float4x4 normalModel;
    float4 color;
    float4 material;
    float4 pbr;
    float4 optical;
    float4 typeData;
    float4x4 inversePattern;
    float4x4 patternTransform;
    float4 patternA;
    float4 patternB;
    float4 patternData;
};

struct RayTriangle
{
    float4 a;
    float4 b;
    float4 c;
};

struct RayPayload
{
    float4 color;
    uint depth;
};

struct HitAttributes
{
    float3 normal;
};

RaytracingAccelerationStructure Scene : register(t0);
StructuredBuffer<RayObject> Objects : register(t1);
StructuredBuffer<RayTriangle> Triangles : register(t2);
RWTexture2D<float4> Output : register(u0);

cbuffer CameraData : register(b0)
{
    float4 cameraOrigin;
    float4 cameraForward;
    float4 cameraRight;
    float4 cameraUp;
    float4 cameraViewport;
    float4 lightPosition;
    float4 lightIntensity;
    float4 background;
};

// 类型编号与 SceneTypes.h 的 ObjectType 一致。
static const float kCubeType = 2.0;
static const float kMeshType = 3.0;

bool CubeInterval(float3 origin, float3 direction, out float entry, out float exitDistance)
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

bool IntersectObject(RayObject object, float3 origin, float3 direction,
                     out float distance, out float3 normal)
{
    // 先把世界射线变换到对象空间，统一使用单位球和半单位平面求交。
    float3 localOrigin = mul(object.inverseModel, float4(origin, 1.0)).xyz;
    float3 localDirection = normalize(mul((float3x3)object.inverseModel, direction));
    float localDistance = 1e30;
    float3 localNormal = 0.0;
    float3 localPointTemp = 0.0;
    float a = 0.0;
    float b = 0.0;
    float c = 0.0;
    float discriminant = 0.0;
    float root = 0.0;
    float first = 0.0;
    float second = 0.0;
    float candidate = 0.0;
    bool hit = false;
    if (object.typeData.x < 0.5)
    {
        // 单位球的二次方程求交。模型矩阵负责半径、位置和旋转缩放。
        float3 offset = localOrigin;
        a = dot(localDirection, localDirection);
        b = 2.0 * dot(offset, localDirection);
        c = dot(offset, offset) - 1.0;
        discriminant = b * b - 4.0 * a * c;
        if (discriminant >= 0.0)
        {
            root = sqrt(discriminant);
            first = (-b - root) / (2.0 * a);
            second = (-b + root) / (2.0 * a);
            localDistance = first > 0.0001 ? first : second;
            if (localDistance > 0.0001)
            {
                localPointTemp = localOrigin + localDirection * localDistance;
                localNormal = normalize(localPointTemp);
                hit = true;
            }
        }
    }
    else if (object.typeData.x == kCubeType)
    {
        // 立方体使用局部空间 [-1, 1] 的 slab 求交。
        float nearDistance;
        float farDistance;
        if (CubeInterval(localOrigin, localDirection, nearDistance, farDistance))
        {
            localDistance = nearDistance > 0.0001 ? nearDistance : farDistance;
            localPointTemp = localOrigin + localDirection * localDistance;
            float3 absolutePoint = abs(localPointTemp);
            if (absolutePoint.x >= absolutePoint.y && absolutePoint.x >= absolutePoint.z)
            {
                localNormal = float3(sign(localPointTemp.x), 0.0, 0.0);
            }
            else if (absolutePoint.y >= absolutePoint.z)
            {
                localNormal = float3(0.0, sign(localPointTemp.y), 0.0);
            }
            else
            {
                localNormal = float3(0.0, 0.0, sign(localPointTemp.z));
            }
            hit = localDistance > 0.0001;
        }
    }
    else if (object.typeData.x == kMeshType)
    {
        for (uint triangleIndex = (uint)object.typeData.z;
             triangleIndex < (uint)(object.typeData.z + object.typeData.w); ++triangleIndex)
        {
            RayTriangle tri = Triangles[triangleIndex];
            float3 edge1 = tri.b.xyz - tri.a.xyz;
            float3 edge2 = tri.c.xyz - tri.a.xyz;
            float3 directionCross = cross(localDirection, edge2);
            float determinant = dot(edge1, directionCross);
            if (abs(determinant) <= 0.00001)
            {
                continue;
            }
            float inverse = 1.0 / determinant;
            float3 delta = localOrigin - tri.a.xyz;
            float u = inverse * dot(delta, directionCross);
            if (u < 0.0 || u > 1.0)
            {
                continue;
            }
            float3 originCross = cross(delta, edge1);
            float v = inverse * dot(localDirection, originCross);
            if (v < 0.0 || u + v > 1.0)
            {
                continue;
            }
            float candidate = inverse * dot(edge2, originCross);
            if (candidate > 0.0001 && candidate < localDistance)
            {
                localDistance = candidate;
                localPointTemp = localOrigin + localDirection * candidate;
                localNormal = normalize(cross(edge1, edge2));
                hit = true;
            }
        }
    }
    else if (abs(localDirection.y) > 0.00001)
    {
        // 平面只接受有限范围 [-0.5, 0.5]，与 CreateMeshes 的网格范围一致。
        candidate = -localOrigin.y / localDirection.y;
        localPointTemp = localOrigin + localDirection * candidate;
        if (candidate > 0.0001 && abs(localPointTemp.x) <= 0.5 && abs(localPointTemp.z) <= 0.5)
        {
            localDistance = candidate;
            localNormal = float3(0.0, 1.0, 0.0);
            hit = true;
        }
    }
    if (!hit)
    {
        distance = 0.0;
        normal = 0.0;
        return false;
    }
    float3 localPoint = localOrigin + localDirection * localDistance;
    float3 worldPoint = mul(object.model, float4(localPoint, 1.0)).xyz;
    distance = dot(worldPoint - origin, direction);
    normal = normalize(mul((float3x3)object.normalModel, localNormal));
    return distance > 0.0001;
}

bool SceneHit(float3 origin, float3 direction, out uint index,
              out float distance, out float3 normal)
{
    // 真实对象目前在结构化缓冲区中线性遍历。全局 AABB 只负责让 DXR 调用命中组。
    index = 0;
    distance = 1e30;
    normal = 0.0;
    bool hit = false;
    uint count = (uint)cameraViewport.z;
    for (uint i = 0; i < count; ++i)
    {
        float candidate;
        float3 candidateNormal;
        if (IntersectObject(Objects[i], origin, direction, candidate, candidateNormal)
            && candidate < distance)
        {
            index = i;
            distance = candidate;
            normal = candidateNormal;
            hit = true;
        }
    }
    return hit;
}

bool Blocked(float3 origin, float3 direction, float maxDistance)
{
    // 阴影射线只需判断最近命中是否位于光源之前。
    uint index;
    float distance;
    float3 normal;
    if (!SceneHit(origin, direction, index, distance, normal))
    {
        return false;
    }
    return distance < maxDistance;
}

static const int kPerlinPermutation[256] = {151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,247,120,234,75,0,26,197,62,94,252,219,203,117,35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175,74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,133,230,220,105,92,41,55,46,245,40,244,102,143,54,65,25,63,161,1,216,80,73,209,76,132,187,208,89,18,169,200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64,52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,207,206,59,227,47,16,58,17,182,189,28,42,223,183,170,213,119,248,152,2,44,154,163,70,221,153,101,155,167,43,172,9,129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104,218,246,97,228,251,34,242,193,238,210,144,12,191,179,162,241,81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,184,84,204,176,115,121,50,45,127,4,150,254,138,236,205,93,222,114,67,29,24,72,243,141,128,195,78,66,215,61,156,180};

int PerlinIndex(int value)
{
    const int wrapped = value % 256;
    return wrapped < 0 ? wrapped + 256 : wrapped;
}

int PerlinPerm(int value)
{
    return kPerlinPermutation[PerlinIndex(value)];
}

float PerlinFade(float value)
{
    return value * value * value * (value * (value * 6.0 - 15.0) + 10.0);
}

float PerlinGradient(int hash, float3 delta)
{
    const int gradient = hash & 15;
    const float u = gradient < 8 ? delta.x : delta.y;
    const float v = gradient < 4
        ? delta.y : (gradient == 12 || gradient == 14 ? delta.x : delta.z);
    return ((gradient & 1) != 0 ? -u : u)
        + ((gradient & 2) != 0 ? -v : v);
}

float PerlinNoise(float3 sampleCoord)
{
    const int3 cell = (int3)floor(sampleCoord);
    const float3 delta = sampleCoord - floor(sampleCoord);
    const float3 fade = float3(PerlinFade(delta.x), PerlinFade(delta.y),
        PerlinFade(delta.z));
    float values[2][2][2];
    for (int z = 0; z < 2; ++z)
    {
        for (int y = 0; y < 2; ++y)
        {
            for (int x = 0; x < 2; ++x)
            {
                const int hash = PerlinPerm(PerlinPerm(PerlinPerm(cell.x + x)
                    + cell.y + y) + cell.z + z);
                values[x][y][z] = PerlinGradient(hash,
                    delta - float3(x, y, z));
            }
        }
    }
    const float x00 = lerp(values[0][0][0], values[1][0][0], fade.x);
    const float x10 = lerp(values[0][1][0], values[1][1][0], fade.x);
    const float x01 = lerp(values[0][0][1], values[1][0][1], fade.x);
    const float x11 = lerp(values[0][1][1], values[1][1][1], fade.x);
    return lerp(lerp(x00, x10, fade.y), lerp(x01, x11, fade.y), fade.z);
}

float3 PerlinOffset(float3 inputCoord, float enabled, float strength, float frequency)
{
    if (enabled < 0.5 || strength == 0.0)
    {
        return inputCoord;
    }
    const float3 sampleCoord = inputCoord * frequency;
    return inputCoord + float3(PerlinNoise(sampleCoord),
        PerlinNoise(sampleCoord + float3(0.0, 0.0, 151.0)),
        PerlinNoise(sampleCoord + float3(0.0, 0.0, 160.0))) * strength;
}


float3 PatternColor(RayObject object, float3 worldPosition)
{
    const bool isPlane = floor(object.patternData.y / 4.0) > 0.5;
    const int patternType = (int)fmod(object.patternData.y, 4.0);
    float3 localSurface = mul(object.inverseModel, float4(worldPosition, 1.0)).xyz;
    if (isPlane)
    {
        localSurface.y = 0.0;
    }
    float3 patternCoord = mul(object.inversePattern,
        float4(localSurface, 1.0)).xyz;
    if (isPlane)
    {
        patternCoord.y = 0.0;
    }
    patternCoord = PerlinOffset(patternCoord, object.patternData.z,
        object.patternData.w, object.patternB.w);

    if (patternType == 1)
    {
        return fmod(floor(patternCoord.x), 2.0) == 0.0
            ? object.patternA.rgb : object.patternB.rgb;
    }
    if (patternType == 2)
    {
        const float offset = isPlane ? 0.5 : 1.0;
        float3 gradientCoord = mul(object.patternTransform,
            float4(localSurface + float3(offset, 0.0, 0.0), 1.0)).xyz;
        gradientCoord = PerlinOffset(gradientCoord, object.patternData.z,
            object.patternData.w, object.patternB.w);
        return lerp(object.patternA.rgb, object.patternB.rgb,
            frac(gradientCoord.x * object.patternA.w));
    }
    if (patternType == 3)
    {
        const float radius = length(patternCoord.xz);
        return fmod(floor(radius), 2.0) == 0.0
            ? object.patternA.rgb : object.patternB.rgb;
    }
    const float cell = floor(patternCoord.x) + floor(patternCoord.y)
        + floor(patternCoord.z);
    return fmod(cell, 2.0) == 0.0 ? object.patternA.rgb : object.patternB.rgb;
}

float3 FresnelSchlick(float viewDotHalf, float3 f0)
{
    return f0 + (1.0 - f0) * pow(1.0 - viewDotHalf, 5.0);
}

float3 PbrColor(RayObject object, float3 baseColor, float3 normal, float3 eye,
    float3 light, float visibility)
{
    // DXR 手动求交后的命中数据仍在世界空间，visibility 由同一对象遍历得到。
    const float pi = 3.14159265358979323846;
    const float metallic = saturate(object.pbr.y);
    const float roughness = clamp(object.pbr.z, 0.04, 1.0);
    const float normalDotView = max(dot(normal, eye), 0.0);
    const float normalDotLight = max(dot(normal, light), 0.0);
    float3 result = baseColor * object.material.x;
    if (normalDotLight <= 0.0 || visibility <= 0.0)
    {
        return result;
    }

    const float3 halfVector = normalize(eye + light);
    const float normalDotHalf = max(dot(normal, halfVector), 0.0);
    const float viewDotHalf = max(dot(eye, halfVector), 0.0);
    const float3 f0 = lerp(float3(0.04, 0.04, 0.04), baseColor, metallic);
    const float3 fresnel = FresnelSchlick(viewDotHalf, f0);
    const float3 diffuseWeight = (1.0 - fresnel) * (1.0 - metallic);
    const float3 diffuse = diffuseWeight * baseColor / pi;
    const float alpha = roughness * roughness;
    const float alphaSquared = alpha * alpha;
    const float denominator = normalDotHalf * normalDotHalf
        * (alphaSquared - 1.0) + 1.0;
    const float distribution = alphaSquared / (pi * denominator * denominator);
    const float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    const float viewGeometry = normalDotView / (normalDotView * (1.0 - k) + k);
    const float lightGeometry = normalDotLight / (normalDotLight * (1.0 - k) + k);
    const float3 specular = fresnel * distribution * viewGeometry * lightGeometry
        / max(4.0 * normalDotView * normalDotLight, 0.000001);
    return result + (diffuse + specular) * normalDotLight * visibility;
}

float3 TraceSurface(float3 origin, float3 direction)
{
    // 计算一次直接光照。阴影通过同一套对象求交实现硬阴影。
    uint index;
    float distance;
    float3 normal;
    if (!SceneHit(origin, direction, index, distance, normal))
    {
        return background.rgb;
    }
    RayObject object = Objects[index];
    float3 hitPoint = origin + direction * distance;
    float3 eye = normalize(-direction);
    normal = dot(normal, eye) < 0.0 ? -normal : normal;
    float3 toLight = lightPosition.xyz - hitPoint;
    float lightDistance = length(toLight);
    float3 lightDirection = toLight / max(lightDistance, 0.0001);
    float diffuse = max(dot(normal, lightDirection), 0.0);
    float3 reflectedLight = reflect(-lightDirection, normal);
    float specular = pow(max(dot(reflectedLight, eye), 0.0), max(object.material.w, 0.001));
    const bool patternEnabled = object.patternData.x > 0.5;
    const float3 baseColor = patternEnabled
        ? PatternColor(object, hitPoint) : object.color.rgb;
    const float visibility = Blocked(hitPoint + normal * 0.001,
        lightDirection, lightDistance) ? 0.0 : 1.0;
    float3 color = baseColor * (object.material.x + object.material.y * diffuse);
    if (object.pbr.x > 0.5)
    {
        color = PbrColor(object, baseColor, normal, eye, lightDirection, visibility);
    }
    else
    {
        if (diffuse > 0.0)
        {
            color += object.material.z * specular;
        }
        if (visibility <= 0.0)
        {
            color = baseColor * object.material.x;
        }
    }
    color *= lightIntensity.rgb;
    return color;
}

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

struct TracePath
{
    float3 origin;
    float3 direction;
    float3 throughput;
    float ior;
    uint depth;
};

float3 TraceColor(float3 origin, float3 direction, uint depth, float currentIor)
{
    // DXR Library 不允许递归函数。用固定路径队列展开反射和折射分支。
    static const uint kMaxTracePaths = 16;
    static const uint kMaxTraceDepth = 4;
    TracePath paths[kMaxTracePaths];
    paths[0].origin = origin;
    paths[0].direction = direction;
    paths[0].throughput = 1.0;
    paths[0].ior = currentIor;
    paths[0].depth = depth;
    uint pathCount = 1;
    float3 color = 0.0;

    for (uint pathIndex = 0; pathIndex < kMaxTracePaths && pathIndex < pathCount; ++pathIndex)
    {
        const TracePath path = paths[pathIndex];
        uint index;
        float distance;
        float3 normal;
        if (!SceneHit(path.origin, path.direction, index, distance, normal))
        {
            color += path.throughput * background.rgb;
            continue;
        }
        RayObject object = Objects[index];
        const float3 hitPoint = path.origin + path.direction * distance;
        const float3 surfaceColor = TraceSurface(path.origin, path.direction);
        const bool inside = dot(normal, path.direction) > 0.0;
        normal = inside ? -normal : normal;
        const float etaI = path.ior;
        const float etaT = inside ? 1.0 : max(object.optical.z, 0.0001);
        const float cosineI = clamp(dot(-path.direction, normal), 0.0, 1.0);
        float reflectionWeight = saturate(object.optical.x);
        float refractionWeight = saturate(object.optical.y);
        if (reflectionWeight > 0.0 && refractionWeight > 0.0)
        {
            const float reflectance = schlick(cosineI, etaI, etaT);
            reflectionWeight *= reflectance;
            refractionWeight *= 1.0 - reflectance;
        }
        color += path.throughput * surfaceColor
            * max(0.0, 1.0 - reflectionWeight - refractionWeight);
        if (path.depth >= kMaxTraceDepth)
        {
            continue;
        }
        if (reflectionWeight > 0.0 && pathCount < kMaxTracePaths)
        {
            paths[pathCount].origin = hitPoint + normal * 0.001;
            paths[pathCount].direction = normalize(reflect(path.direction, normal));
            paths[pathCount].throughput = path.throughput * reflectionWeight;
            paths[pathCount].ior = etaI;
            paths[pathCount].depth = path.depth + 1;
            ++pathCount;
        }
        const float ratio = etaI / etaT;
        const float sineSquaredT = ratio * ratio * (1.0 - cosineI * cosineI);
        if (refractionWeight > 0.0 && sineSquaredT <= 1.0
            && pathCount < kMaxTracePaths)
        {
            const float cosineT = sqrt(1.0 - sineSquaredT);
            paths[pathCount].origin = hitPoint - normal * 0.001;
            paths[pathCount].direction = normalize(path.direction * ratio
                + normal * (ratio * cosineI - cosineT));
            paths[pathCount].throughput = path.throughput * refractionWeight;
            paths[pathCount].ior = etaT;
            paths[pathCount].depth = path.depth + 1;
            ++pathCount;
        }
    }
    return color;
}

[shader("raygeneration")]
void RayGen()
{
    // 每个 DispatchRays 像素生成一条中心采样射线，并将结果写入 UAV。
    uint2 pixel = DispatchRaysIndex().xy;
    uint2 size = DispatchRaysDimensions().xy;
    float2 sample = (float2(pixel) + 0.5) / float2(size);
    float2 offset = sample * 2.0 - 1.0;
    float3 direction = normalize(cameraForward.xyz
        + cameraRight.xyz * offset.x * cameraViewport.x
        + cameraUp.xyz * offset.y * cameraViewport.y);
    RayPayload payload;
    payload.depth = 0;
    payload.color = float4(background.rgb, 1.0);
    RayDesc ray;
    ray.Origin = cameraOrigin.xyz;
    ray.Direction = direction;
    ray.TMin = 0.001;
    ray.TMax = 1000.0;
    TraceRay(Scene, RAY_FLAG_NONE, 0xff, 0, 1, 0, ray, payload);
    // 在线性空间完成路径累加，写入显示纹理时与 GLSL 使用相同伽马。
    const float gamma = 2.2;
    Output[pixel] = float4(pow(saturate(payload.color.rgb), 1.0 / gamma), 1.0);
}

[shader("miss")]
void Miss(inout RayPayload payload)
{
    // 主射线没有命中时使用编辑器统一的 CornflowerBlue 背景。
    payload.color = float4(background.rgb, 1.0);
}

[shader("miss")]
void ShadowMiss(inout RayPayload payload)
{
    payload.color = 0.0;
}

[shader("anyhit")]
void ShadowAnyHit(inout RayPayload payload, HitAttributes attributes)
{
    payload.color = 1.0;
    AcceptHitAndEndSearch();
}

[shader("intersection")]
void Intersection()
{
    // 全局 AABB 的交点由自定义求交函数重新计算，报告一个占位命中。
    HitAttributes attributes;
    attributes.normal = 0.0;
    ReportHit(RayTMin(), 0, attributes);
}

[shader("closesthit")]
void ClosestHit(inout RayPayload payload, HitAttributes attributes)
{
    // 命中组只负责把世界射线交给场景求交和材质着色逻辑。
    payload.color = float4(TraceColor(WorldRayOrigin(), WorldRayDirection(),
        payload.depth, 1.0), 1.0);
}
)";

        glm::mat4 Model(const SceneObject& object)
        {
            // 场景对象的基础变换不包含原始几何尺寸，DX12 在这里补上半径或平面尺寸。
            const auto dimensions = object.Type() == ObjectType::Sphere
                ? glm::vec3(object.Radius())
                : object.Type() == ObjectType::Plane
                    ? glm::vec3(object.PlaneSize().x, 1.0f, object.PlaneSize().y)
                    : glm::vec3(1.0f);
            return glm::scale(object.GetTransform().Matrix(), dimensions);
        }

        void Store(std::vector<std::uint32_t>& values, std::size_t offset,
                   const void* data, std::size_t bytes)
        {
            // 根常量按 DWORD 数组提交，offset 以 DWORD 为单位。
            std::memcpy(values.data() + offset, data, bytes);
        }

        D3D12_RESOURCE_DESC BufferDesc(UINT64 size)
        {
            // 创建线性缓冲描述，上传堆、加速结构和 readback 都复用该布局。
            D3D12_RESOURCE_DESC description{};
            description.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            description.Width = size;
            description.Height = 1;
            description.DepthOrArraySize = 1;
            description.MipLevels = 1;
            description.Format = DXGI_FORMAT_UNKNOWN;
            description.SampleDesc = {1, 0};
            description.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            return description;
        }

        D3D12_RESOURCE_DESC TextureDesc(DXGI_FORMAT format, UINT width, UINT height,
                                        D3D12_RESOURCE_FLAGS flags)
        {
            // 创建二维离屏纹理描述，flags 由光栅 RTV 或 DXR UAV 使用方决定。
            D3D12_RESOURCE_DESC description{};
            description.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            description.Width = width;
            description.Height = height;
            description.DepthOrArraySize = 1;
            description.MipLevels = 1;
            description.Format = format;
            description.SampleDesc = {1, 0};
            description.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            description.Flags = flags;
            return description;
        }

        D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* resource,
                                          D3D12_RESOURCE_STATES before,
                                          D3D12_RESOURCE_STATES after)
        {
            // 统一生成资源状态转换屏障，避免每个渲染路径重复填写结构体。
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = resource;
            barrier.Transition.StateBefore = before;
            barrier.Transition.StateAfter = after;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            return barrier;
        }
    }

    Dx12Renderer::Dx12Renderer(bool rayTracing)
        : rayTracing_(rayTracing)
    {
    }

    bool Dx12Renderer::Init(std::string& error)
    {
        // 先初始化 CPU 拾取器，再创建 DX12 资源。任一步失败都走统一清理路径。
        if (!picker_.Init(error))
        {
            Shutdown();
            return false;
        }

        if (!CreateDevice(error))
        {
            Shutdown();
            return false;
        }
        if (!CreatePipeline(error))
        {
            Shutdown();
            return false;
        }
        if (!CreateMeshes(error)
            || (rayTracing_ && (!CreateRayPipeline(error) || !CreateRayResources(error))))
        {
            Shutdown();
            return false;
        }

        // DXR 需要硬件特性检查。UI 通过初始化失败信息拒绝不支持 DXR 的适配器。
        if (rayTracing_ && !rayTracingSupported_)
        {
            error = "当前适配器不支持 DXR";
            Shutdown();
            return false;
        }
        return true;
    }

    void Dx12Renderer::Shutdown()
    {
        // 先等待 GPU，再释放资源。这样 readback、命令列表和描述符不会被并发访问。
        WaitGpu();
        ReleaseTarget();
        sphere_ = {};
        plane_ = {};
        cube_ = {};
        objectMeshes_.clear();
        rasterConstantBuffers_.clear();
        picker_.Shutdown();
        gridPipeline_.Reset();
        pipeline_.Reset();
        rootSignature_.Reset();
        rayObjectBuffer_.Reset();
        rayTlasScratch_.Reset();
        rayTlas_.Reset();
        rayInstanceBuffer_.Reset();
        rayBlasScratch_.Reset();
        rayBlas_.Reset();
        rayAabbBuffer_.Reset();
        rayShaderTable_.Reset();
        rayUavHeap_.Reset();
        rayProperties_.Reset();
        rayState_.Reset();
        rayRootSignature_.Reset();
        rayDevice_.Reset();
        commandList_.Reset();
        allocator_.Reset();
        queue_.Reset();
        fence_.Reset();
        device_.Reset();
        factory_.Reset();
        if (fenceEvent_ != nullptr)
        {
            CloseHandle(fenceEvent_);
            fenceEvent_ = nullptr;
        }
        if (displayTexture_ != 0)
        {
            glDeleteTextures(1, &displayTexture_);
            displayTexture_ = 0;
        }
    }

    void Dx12Renderer::Resize(int width, int height)
    {
        // 视口尺寸改变时重建 DX12 目标和对应的 OpenGL 显示纹理。
        if (width <= 0 || height <= 0 || (width == width_ && height == height_))
        {
            return;
        }
        if (!CreateTarget(width, height))
        {
            ReleaseTarget();
        }
    }

    void Dx12Renderer::Render(const Scene& scene, const Camera& camera)
    {
        // 上帧已等待 GPU 完成，可释放已删除对象的缓存。
        std::erase_if(objectMeshes_, [&scene](const auto& entry)
        {
            const auto* object = scene.Find(entry.first);
            return !object || object->Type() != ObjectType::Mesh;
        });

        // 一个后端同时支持图形 PSO 和 DXR 两条路径，输出接口保持一致。
        if (rayTracing_)
        {
            RenderRay(scene, camera);
            return;
        }
        if (!colorTarget_ || !depthTarget_ || !readback_ || width_ <= 0 || height_ <= 0)
        {
            return;
        }

        // 光栅路径每帧录制新的命令列表，并把离屏颜色复制到 readback。
        allocator_->Reset();
        commandList_->Reset(allocator_.Get(), pipeline_.Get());
        rasterConstantBuffers_.clear();

        if (colorState_ != D3D12_RESOURCE_STATE_RENDER_TARGET)
        {
            const auto barrier = Transition(colorTarget_.Get(), colorState_,
                D3D12_RESOURCE_STATE_RENDER_TARGET);
            commandList_->ResourceBarrier(1, &barrier);
            colorState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
        }

        const auto rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        const auto dsv = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
        commandList_->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
        const float background[] = {kCornflowerBlue[0], kCornflowerBlue[1], kCornflowerBlue[2], 1.0f};
        commandList_->ClearRenderTargetView(rtv, background, 0, nullptr);
        commandList_->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

        const D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width_),
            static_cast<float>(height_), 0.0f, 1.0f};
        const D3D12_RECT scissor{0, 0, width_, height_};
        commandList_->RSSetViewports(1, &viewport);
        commandList_->RSSetScissorRects(1, &scissor);
        commandList_->SetGraphicsRootSignature(rootSignature_.Get());
        commandList_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        const auto view = camera.View();
        const auto projection = camera.Projection(static_cast<float>(width_)
            / static_cast<float>(height_));
        DrawGrid(camera, view, projection);
        commandList_->SetPipelineState(pipeline_.Get());
        for (const auto& object : scene.Objects())
        {
            if (object.Visible())
            {
                DrawObject(object, scene, camera, view, projection);
            }
        }

        // ImGui 最终读取的是 OpenGL 纹理，因此必须在提交前转换并复制颜色目标。
        const auto barrier = Transition(colorTarget_.Get(),
            D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
        commandList_->ResourceBarrier(1, &barrier);
        colorState_ = D3D12_RESOURCE_STATE_COPY_SOURCE;

        D3D12_TEXTURE_COPY_LOCATION source{};
        source.pResource = colorTarget_.Get();
        source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        source.SubresourceIndex = 0;
        D3D12_TEXTURE_COPY_LOCATION destination{};
        destination.pResource = readback_.Get();
        destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        UINT rows = 0;
        UINT64 rowSize = 0;
        UINT64 totalSize = 0;
        const auto description = colorTarget_->GetDesc();
        device_->GetCopyableFootprints(&description, 0, 1, 0,
            &destination.PlacedFootprint, &rows, &rowSize, &totalSize);
        commandList_->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        commandList_->Close();
        ID3D12CommandList* lists[] = {commandList_.Get()};
        queue_->ExecuteCommandLists(1, lists);
        WaitGpu();
        UploadDisplayTexture();
    }

    std::uintptr_t Dx12Renderer::Texture() const
    {
        // IViewportBackend 只暴露显示纹理句柄，编辑器无需知道后端类型。
        return static_cast<std::uintptr_t>(displayTexture_);
    }

    bool Dx12Renderer::Pick(const Scene& scene, const Camera& camera,
                            const glm::vec2& mouse, const glm::vec2& origin,
                            const glm::vec2& size, std::uint64_t& id) const
    {
        // DX12 图像和 OpenGL 图像共用选择结果，保证编辑器交互一致。
        return picker_.Pick(scene, camera, mouse, origin, size, id);
    }

    bool Dx12Renderer::CreateDevice(std::string& error)
    {
        // 优先枚举第一块硬件适配器，跳过软件适配器；创建失败时让 D3D12 自行选择。
        if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory_))))
        {
            error = "DXGI 工厂创建失败";
            return false;
        }

        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        for (UINT index = 0;
             factory_->EnumAdapters1(index, &adapter) != DXGI_ERROR_NOT_FOUND;
             ++index)
        {
            DXGI_ADAPTER_DESC1 description{};
            adapter->GetDesc1(&description);
            if ((description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
            {
                adapter.Reset();
                continue;
            }
            if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_1,
                IID_PPV_ARGS(&device_))))
            {
                break;
            }
            adapter.Reset();
        }
        if (!device_ && FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_1,
            IID_PPV_ARGS(&device_))))
        {
            error = "DX12 设备创建失败";
            return false;
        }

        D3D12_FEATURE_DATA_D3D12_OPTIONS5 options{};
        if (SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5,
            &options, sizeof(options))))
        {
            rayTracingSupported_ = options.RaytracingTier
                >= D3D12_RAYTRACING_TIER_1_0;
        }
        if (rayTracing_ && !rayTracingSupported_)
        {
            error = "当前适配器不支持 DXR";
            return false;
        }
        if (rayTracing_ && FAILED(device_.As(&rayDevice_)))
        {
            error = "DXR 设备接口创建失败";
            return false;
        }

        D3D12_COMMAND_QUEUE_DESC queueDescription{};
        // 所有光栅、复制和 DXR 命令共用一个 direct 队列和一个 fence。
        queueDescription.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (FAILED(device_->CreateCommandQueue(&queueDescription,
            IID_PPV_ARGS(&queue_)))
            || FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&allocator_)))
            || FAILED(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                allocator_.Get(), nullptr, IID_PPV_ARGS(&commandList_)))
            || FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE,
                IID_PPV_ARGS(&fence_))))
        {
            error = "DX12 命令队列创建失败";
            return false;
        }
        commandList_->Close();
        fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (fenceEvent_ == nullptr)
        {
            error = "DX12 Fence 事件创建失败";
            return false;
        }
        return true;
    }

    bool Dx12Renderer::CreatePipeline(std::string& error)
    {
        // 光栅根签名使用根 CBV，Pattern 参数较多，放入常量缓冲更清晰。
        D3D12_ROOT_PARAMETER parameter{};
        parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        parameter.Descriptor.ShaderRegister = 0;
        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        const D3D12_ROOT_SIGNATURE_DESC description{
            1, &parameter, 0, nullptr,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT
        };
        Microsoft::WRL::ComPtr<ID3DBlob> serialized;
        Microsoft::WRL::ComPtr<ID3DBlob> diagnostics;
        if (FAILED(D3D12SerializeRootSignature(&description,
            D3D_ROOT_SIGNATURE_VERSION_1, &serialized, &diagnostics)))
        {
            error = diagnostics ? static_cast<const char*>(diagnostics->GetBufferPointer())
                : "DX12 根签名序列化失败";
            return false;
        }
        if (FAILED(device_->CreateRootSignature(0, serialized->GetBufferPointer(),
            serialized->GetBufferSize(), IID_PPV_ARGS(&rootSignature_))))
        {
            error = "DX12 根签名创建失败";
            return false;
        }

        Microsoft::WRL::ComPtr<ID3DBlob> vertexShader;
        Microsoft::WRL::ComPtr<ID3DBlob> pixelShader;
        if (!Compile(kRasterShader, "VSMain", "vs_5_1", vertexShader, error)
            || !Compile(kRasterShader, "PSMain", "ps_5_1", pixelShader, error))
        {
            return false;
        }

        const D3D12_INPUT_ELEMENT_DESC input[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12,
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
        };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline{};
        // PSO 固定为不剔除的三角形列表，以便平面双面可见并匹配编辑器预览。
        pipeline.pRootSignature = rootSignature_.Get();
        pipeline.VS = {vertexShader->GetBufferPointer(), vertexShader->GetBufferSize()};
        pipeline.PS = {pixelShader->GetBufferPointer(), pixelShader->GetBufferSize()};
        D3D12_BLEND_DESC blend{};
        blend.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pipeline.BlendState = blend;
        D3D12_RASTERIZER_DESC rasterizer{};
        rasterizer.FillMode = D3D12_FILL_MODE_SOLID;
        rasterizer.CullMode = D3D12_CULL_MODE_NONE;
        rasterizer.FrontCounterClockwise = FALSE;
        rasterizer.DepthBias = D3D12_DEFAULT_DEPTH_BIAS;
        rasterizer.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
        rasterizer.SlopeScaledDepthBias = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
        rasterizer.DepthClipEnable = TRUE;
        rasterizer.MultisampleEnable = FALSE;
        rasterizer.AntialiasedLineEnable = FALSE;
        rasterizer.ForcedSampleCount = 0;
        rasterizer.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
        pipeline.RasterizerState = rasterizer;
        pipeline.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        D3D12_DEPTH_STENCIL_DESC depthStencil{};
        depthStencil.DepthEnable = TRUE;
        depthStencil.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        depthStencil.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        depthStencil.StencilEnable = FALSE;
        pipeline.DepthStencilState = depthStencil;
        pipeline.InputLayout = {input, static_cast<UINT>(std::size(input))};
        pipeline.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline.NumRenderTargets = 1;
        pipeline.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        pipeline.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;

        // 单采样也受掩码控制。零初始化会屏蔽全部绘制，只留下清屏色。
        pipeline.SampleMask = D3D12_DEFAULT_SAMPLE_MASK;
        pipeline.SampleDesc = {1, 0};
        if (FAILED(device_->CreateGraphicsPipelineState(&pipeline,
            IID_PPV_ARGS(&pipeline_))))
        {
            error = "DX12 图形管线创建失败";
            return false;
        }
        // 辅助网格先画且不写深度，地面和下方物体仍可正常覆盖它。
        pipeline.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        if (FAILED(device_->CreateGraphicsPipelineState(&pipeline,
            IID_PPV_ARGS(&gridPipeline_))))
        {
            error = "DX12 网格管线创建失败";
            return false;
        }
        return true;
    }

    bool Dx12Renderer::CreateRayPipeline(std::string& error)
    {
        // DXR 状态对象包含一条 ray-generation、一组 miss 和一个程序化命中组。
        Microsoft::WRL::ComPtr<IDxcBlob> library;
        if (!CompileRayLibrary(library, error))
        {
            return false;
        }

        D3D12_DESCRIPTOR_RANGE outputRange{};
        outputRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
        outputRange.NumDescriptors = 1;
        D3D12_ROOT_PARAMETER parameters[5]{};
        // 根参数顺序必须与 RenderRay 的绑定顺序一致：UAV、TLAS、对象、三角形、相机。
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[0].DescriptorTable.NumDescriptorRanges = 1;
        parameters[0].DescriptorTable.pDescriptorRanges = &outputRange;
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[1].Descriptor.ShaderRegister = 0;
        parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[2].Descriptor.ShaderRegister = 1;
        parameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[3].Descriptor.ShaderRegister = 2;
        parameters[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[4].Constants.Num32BitValues = 32;
        parameters[4].Constants.ShaderRegister = 0;
        const D3D12_ROOT_SIGNATURE_DESC rootDescription{
            static_cast<UINT>(std::size(parameters)), parameters, 0, nullptr,
            D3D12_ROOT_SIGNATURE_FLAG_NONE
        };
        Microsoft::WRL::ComPtr<ID3DBlob> serialized;
        Microsoft::WRL::ComPtr<ID3DBlob> diagnostics;
        if (FAILED(D3D12SerializeRootSignature(&rootDescription,
            D3D_ROOT_SIGNATURE_VERSION_1, &serialized, &diagnostics)))
        {
            error = diagnostics ? static_cast<const char*>(diagnostics->GetBufferPointer())
                : "DXR 根签名序列化失败";
            return false;
        }
        if (FAILED(device_->CreateRootSignature(0, serialized->GetBufferPointer(),
            serialized->GetBufferSize(), IID_PPV_ARGS(&rayRootSignature_))))
        {
            error = "DXR 根签名创建失败";
            return false;
        }

        const D3D12_EXPORT_DESC exports[] = {
            {L"RayGen", nullptr, D3D12_EXPORT_FLAG_NONE},
            {L"Miss", nullptr, D3D12_EXPORT_FLAG_NONE},
            {L"ShadowMiss", nullptr, D3D12_EXPORT_FLAG_NONE},
            {L"ClosestHit", nullptr, D3D12_EXPORT_FLAG_NONE},
            {L"Intersection", nullptr, D3D12_EXPORT_FLAG_NONE},
            {L"ShadowAnyHit", nullptr, D3D12_EXPORT_FLAG_NONE}
        };
        const D3D12_DXIL_LIBRARY_DESC libraryDescription{
            {library->GetBufferPointer(), library->GetBufferSize()},
            static_cast<UINT>(std::size(exports)), exports
        };
        const D3D12_HIT_GROUP_DESC hitGroup{
            L"HitGroup", D3D12_HIT_GROUP_TYPE_PROCEDURAL_PRIMITIVE,
            L"ShadowAnyHit", L"ClosestHit", L"Intersection"
        };
        const D3D12_RAYTRACING_SHADER_CONFIG shaderConfig{32, 16};
        const D3D12_GLOBAL_ROOT_SIGNATURE globalRoot{rayRootSignature_.Get()};
        const D3D12_RAYTRACING_PIPELINE_CONFIG pipelineConfig{2};
        // 最大递归深度为 2，对应当前着色器的一次反射/折射近似。
        D3D12_STATE_SUBOBJECT subobjects[5]{};
        subobjects[0] = {D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY, &libraryDescription};
        subobjects[1] = {D3D12_STATE_SUBOBJECT_TYPE_HIT_GROUP, &hitGroup};
        subobjects[2] = {D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG, &shaderConfig};
        subobjects[3] = {D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE, &globalRoot};
        subobjects[4] = {D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG, &pipelineConfig};
        const D3D12_STATE_OBJECT_DESC stateDescription{
            D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE,
            static_cast<UINT>(std::size(subobjects)), subobjects
        };
        if (FAILED(rayDevice_->CreateStateObject(&stateDescription,
            IID_PPV_ARGS(&rayState_)))
            || FAILED(rayState_.As(&rayProperties_)))
        {
            error = "DXR 状态对象创建失败";
            return false;
        }

        const UINT identifierSize = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES;
        // Shader Table 由四个固定大小记录组成，顺序与 DispatchRays 描述一致。
        rayRecordSize_ = (identifierSize + D3D12_RAYTRACING_SHADER_RECORD_BYTE_ALIGNMENT - 1)
            & ~(D3D12_RAYTRACING_SHADER_RECORD_BYTE_ALIGNMENT - 1);
        std::vector<std::uint8_t> table(rayRecordSize_ * 4);
        const auto copyIdentifier = [&](UINT index, const wchar_t* name)
        {
            const void* identifier = rayProperties_->GetShaderIdentifier(name);
            if (identifier == nullptr)
            {
                return false;
            }
            std::memcpy(table.data() + static_cast<std::size_t>(index) * rayRecordSize_,
                identifier, identifierSize);
            return true;
        };
        if (!copyIdentifier(0, L"RayGen") || !copyIdentifier(1, L"Miss")
            || !copyIdentifier(2, L"ShadowMiss") || !copyIdentifier(3, L"HitGroup"))
        {
            error = "DXR Shader 标识符获取失败";
            return false;
        }
        return CreateBuffer(table.data(), table.size(), rayShaderTable_, error);
    }

    bool Dx12Renderer::CreateRayResources(std::string& error)
    {
        // 当前版本只创建一个覆盖场景的 AABB。
        // 这让 DXR 调度和自定义求交先跑通，独立对象 AABB/BVH 留待后续优化。
        D3D12_RAYTRACING_AABB bounds{-500.0f, -500.0f, -500.0f,
            500.0f, 500.0f, 500.0f};
        if (!CreateBuffer(&bounds, sizeof(bounds), rayAabbBuffer_, error))
        {
            return false;
        }
        D3D12_RAYTRACING_GEOMETRY_DESC geometry{};
        geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_PROCEDURAL_PRIMITIVE_AABBS;
        geometry.AABBs.AABBCount = 1;
        geometry.AABBs.AABBs.StartAddress = rayAabbBuffer_->GetGPUVirtualAddress();
        geometry.AABBs.AABBs.StrideInBytes = sizeof(D3D12_RAYTRACING_AABB);
        geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS bottomInputs{};
        // BLAS 只描述这个程序化 AABB，不承载球体和平面的真实三角形。
        bottomInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        bottomInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        bottomInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        bottomInputs.NumDescs = 1;
        bottomInputs.pGeometryDescs = &geometry;
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO bottomInfo{};
        rayDevice_->GetRaytracingAccelerationStructurePrebuildInfo(&bottomInputs, &bottomInfo);
        const D3D12_HEAP_PROPERTIES defaultHeap{D3D12_HEAP_TYPE_DEFAULT,
            D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
        const auto createAsBuffer = [&](UINT64 size, D3D12_RESOURCE_STATES state,
                                        Microsoft::WRL::ComPtr<ID3D12Resource>& resource)
        {
            auto description = BufferDesc(size);
            description.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            return SUCCEEDED(device_->CreateCommittedResource(&defaultHeap,
                D3D12_HEAP_FLAG_NONE, &description, state, nullptr,
                IID_PPV_ARGS(&resource)));
        };
        if (!createAsBuffer(bottomInfo.ScratchDataSizeInBytes,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, rayBlasScratch_)
            || !createAsBuffer(bottomInfo.ResultDataMaxSizeInBytes,
                D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, rayBlas_))
        {
            error = "DXR BLAS 缓冲创建失败";
            return false;
        }
        D3D12_RAYTRACING_INSTANCE_DESC instance{};
        // TLAS 通过一个实例引用 BLAS。实际对象索引由结构化对象缓冲区提供。
        instance.Transform[0][0] = 1.0f;
        instance.Transform[1][1] = 1.0f;
        instance.Transform[2][2] = 1.0f;
        instance.InstanceMask = 0xff;
        instance.AccelerationStructure = rayBlas_->GetGPUVirtualAddress();
        if (!CreateBuffer(&instance, sizeof(instance), rayInstanceBuffer_, error))
        {
            return false;
        }
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS topInputs{};
        topInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
        topInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        topInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        topInputs.NumDescs = 1;
        topInputs.InstanceDescs = rayInstanceBuffer_->GetGPUVirtualAddress();
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO topInfo{};
        rayDevice_->GetRaytracingAccelerationStructurePrebuildInfo(&topInputs, &topInfo);
        if (!createAsBuffer(topInfo.ScratchDataSizeInBytes,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, rayTlasScratch_)
            || !createAsBuffer(topInfo.ResultDataMaxSizeInBytes,
                D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, rayTlas_))
        {
            error = "DXR TLAS 缓冲创建失败";
            return false;
        }

        allocator_->Reset();
        commandList_->Reset(allocator_.Get(), nullptr);
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> rayList;
        if (FAILED(commandList_.As(&rayList)))
        {
            error = "DXR 命令列表接口创建失败";
            return false;
        }
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC bottomBuild{};
        // BLAS 必须先完成，再用 UAV barrier 保证 TLAS 读取到完整结果。
        bottomBuild.Inputs = bottomInputs;
        bottomBuild.ScratchAccelerationStructureData = rayBlasScratch_->GetGPUVirtualAddress();
        bottomBuild.DestAccelerationStructureData = rayBlas_->GetGPUVirtualAddress();
        rayList->BuildRaytracingAccelerationStructure(&bottomBuild, 0, nullptr);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        barrier.UAV.pResource = rayBlas_.Get();
        rayList->ResourceBarrier(1, &barrier);
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC topBuild{};
        topBuild.Inputs = topInputs;
        topBuild.ScratchAccelerationStructureData = rayTlasScratch_->GetGPUVirtualAddress();
        topBuild.DestAccelerationStructureData = rayTlas_->GetGPUVirtualAddress();
        rayList->BuildRaytracingAccelerationStructure(&topBuild, 0, nullptr);
        rayList->Close();
        ID3D12CommandList* lists[] = {commandList_.Get()};
        queue_->ExecuteCommandLists(1, lists);
        WaitGpu();

        const D3D12_DESCRIPTOR_HEAP_DESC heapDescription{
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1,
            D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0
        };
        if (FAILED(device_->CreateDescriptorHeap(&heapDescription,
            IID_PPV_ARGS(&rayUavHeap_))))
        {
            error = "DXR UAV 描述符堆创建失败";
            return false;
        }
        rayDescriptorStride_ = device_->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        return true;
    }

    bool Dx12Renderer::CreateMeshes(std::string& error)
    {
        // 光栅路径使用共享单位球网格和单位平面网格，对象尺寸由 Model() 补齐。
        std::vector<Vertex> sphereVertices;
        std::vector<std::uint32_t> sphereIndices;
        for (int ring = 0; ring <= kSphereRings; ++ring)
        {
            // 经纬线采样生成平滑法线球体，避免每个场景对象重复分配网格。
            const float v = static_cast<float>(ring) / static_cast<float>(kSphereRings);
            const float phi = v * kPi;
            for (int segment = 0; segment <= kSphereSegments; ++segment)
            {
                const float u = static_cast<float>(segment)
                    / static_cast<float>(kSphereSegments);
                const float theta = u * kPi * 2.0f;
                const glm::vec3 normal(std::sin(phi) * std::cos(theta),
                    std::cos(phi), std::sin(phi) * std::sin(theta));
                sphereVertices.push_back({normal, normal});
            }
        }
        for (int ring = 0; ring < kSphereRings; ++ring)
        {
            for (int segment = 0; segment < kSphereSegments; ++segment)
            {
                const std::uint32_t row = kSphereSegments + 1;
                const std::uint32_t first = static_cast<std::uint32_t>(ring) * row
                    + static_cast<std::uint32_t>(segment);
                const std::uint32_t second = first + row;
                sphereIndices.insert(sphereIndices.end(),
                    {first, second, first + 1, second, second + 1, first + 1});
            }
        }
        const std::vector<Vertex> planeVertices = {
            {{-kPlaneHalfExtent, 0.0f, -kPlaneHalfExtent}, {0.0f, 1.0f, 0.0f}},
            {{ kPlaneHalfExtent, 0.0f, -kPlaneHalfExtent}, {0.0f, 1.0f, 0.0f}},
            {{ kPlaneHalfExtent, 0.0f,  kPlaneHalfExtent}, {0.0f, 1.0f, 0.0f}},
            {{-kPlaneHalfExtent, 0.0f,  kPlaneHalfExtent}, {0.0f, 1.0f, 0.0f}}
        };
        const std::vector<std::uint32_t> planeIndices = {0, 1, 2, 0, 2, 3};
        const std::vector<Vertex> cubeVertices = {
            {{-1, -1, -1}, {0, 0, -1}}, {{1, -1, -1}, {0, 0, -1}},
            {{1, 1, -1}, {0, 0, -1}}, {{-1, 1, -1}, {0, 0, -1}},
            {{-1, -1, 1}, {0, 0, 1}}, {{-1, 1, 1}, {0, 0, 1}},
            {{1, 1, 1}, {0, 0, 1}}, {{1, -1, 1}, {0, 0, 1}},
            {{-1, -1, -1}, {-1, 0, 0}}, {{-1, 1, -1}, {-1, 0, 0}},
            {{-1, 1, 1}, {-1, 0, 0}}, {{-1, -1, 1}, {-1, 0, 0}},
            {{1, -1, -1}, {1, 0, 0}}, {{1, -1, 1}, {1, 0, 0}},
            {{1, 1, 1}, {1, 0, 0}}, {{1, 1, -1}, {1, 0, 0}},
            {{-1, 1, -1}, {0, 1, 0}}, {{1, 1, -1}, {0, 1, 0}},
            {{1, 1, 1}, {0, 1, 0}}, {{-1, 1, 1}, {0, 1, 0}},
            {{-1, -1, -1}, {0, -1, 0}}, {{-1, -1, 1}, {0, -1, 0}},
            {{1, -1, 1}, {0, -1, 0}}, {{1, -1, -1}, {0, -1, 0}}
        };
        const std::vector<std::uint32_t> cubeIndices = {
            0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7,
            8, 9, 10, 8, 10, 11, 12, 13, 14, 12, 14, 15,
            16, 17, 18, 16, 18, 19, 20, 21, 22, 20, 22, 23
        };
        if (!CreateBuffer(sphereVertices.data(), sphereVertices.size() * sizeof(Vertex),
            sphere_.vertexBuffer, error)
            || !CreateBuffer(sphereIndices.data(), sphereIndices.size() * sizeof(std::uint32_t),
                sphere_.indexBuffer, error)
            || !CreateBuffer(planeVertices.data(), planeVertices.size() * sizeof(Vertex),
                plane_.vertexBuffer, error)
            || !CreateBuffer(planeIndices.data(), planeIndices.size() * sizeof(std::uint32_t),
                plane_.indexBuffer, error)
            || !CreateBuffer(cubeVertices.data(), cubeVertices.size() * sizeof(Vertex),
                cube_.vertexBuffer, error)
            || !CreateBuffer(cubeIndices.data(), cubeIndices.size() * sizeof(std::uint32_t),
                cube_.indexBuffer, error))
        {
            return false;
        }
        sphere_.vertexView = {sphere_.vertexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(sphereVertices.size() * sizeof(Vertex)), sizeof(Vertex)};
        sphere_.indexView = {sphere_.indexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(sphereIndices.size() * sizeof(std::uint32_t)),
            DXGI_FORMAT_R32_UINT};
        sphere_.indexCount = static_cast<UINT>(sphereIndices.size());
        plane_.vertexView = {plane_.vertexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(planeVertices.size() * sizeof(Vertex)), sizeof(Vertex)};
        plane_.indexView = {plane_.indexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(planeIndices.size() * sizeof(std::uint32_t)), DXGI_FORMAT_R32_UINT};
        plane_.indexCount = static_cast<UINT>(planeIndices.size());
        cube_.vertexView = {cube_.vertexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(cubeVertices.size() * sizeof(Vertex)), sizeof(Vertex)};
        cube_.indexView = {cube_.indexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(cubeIndices.size() * sizeof(std::uint32_t)), DXGI_FORMAT_R32_UINT};
        cube_.indexCount = static_cast<UINT>(cubeIndices.size());
        return true;
    }

    bool Dx12Renderer::CreateObjectMesh(const SceneObject& object, Mesh& mesh,
                                        std::string& error)
    {
        if (object.MeshPositions().empty() || object.MeshIndices().empty()
            || object.MeshPositions().size() != object.MeshNormals().size())
        {
            error = "OBJ mesh has no valid vertices";
            return false;
        }

        std::vector<Vertex> vertices;
        vertices.reserve(object.MeshPositions().size());
        for (std::size_t index = 0; index < object.MeshPositions().size(); ++index)
        {
            vertices.push_back({object.MeshPositions()[index], object.MeshNormals()[index]});
        }
        if (!CreateBuffer(vertices.data(), vertices.size() * sizeof(Vertex),
            mesh.vertexBuffer, error)
            || !CreateBuffer(object.MeshIndices().data(),
                object.MeshIndices().size() * sizeof(std::uint32_t),
                mesh.indexBuffer, error))
        {
            return false;
        }
        mesh.vertexView = {mesh.vertexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(vertices.size() * sizeof(Vertex)), sizeof(Vertex)};
        mesh.indexView = {mesh.indexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(object.MeshIndices().size() * sizeof(std::uint32_t)),
            DXGI_FORMAT_R32_UINT};
        mesh.indexCount = static_cast<UINT>(object.MeshIndices().size());
        mesh.modelPath = object.ModelPath();
        return true;
    }

    bool Dx12Renderer::CreateTarget(int width, int height)
    {
        // 同时创建两类目标：DX12 离屏纹理用于渲染，OpenGL 纹理用于 ImGui 显示。
        ReleaseTarget();
        width_ = width;
        height_ = height;
        pixels_.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
        if (displayTexture_ == 0)
        {
            glGenTextures(1, &displayTexture_);
        }
        glBindTexture(GL_TEXTURE_2D, displayTexture_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA,
            GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);

        // DXR 需要 UAV，光栅路径只需要 RTV；两条路径共用颜色资源。
        const auto texture = TextureDesc(DXGI_FORMAT_R8G8B8A8_UNORM, width, height,
            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET
            | (rayTracing_ ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS
                           : D3D12_RESOURCE_FLAG_NONE));
        const D3D12_HEAP_PROPERTIES defaultHeap{D3D12_HEAP_TYPE_DEFAULT,
            D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
        const float clear[] = {kCornflowerBlue[0], kCornflowerBlue[1], kCornflowerBlue[2], 1.0f};
        const D3D12_CLEAR_VALUE clearValue{DXGI_FORMAT_R8G8B8A8_UNORM, {clear[0], clear[1], clear[2], clear[3]}};
        const auto initialState = rayTracing_ ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS
            : D3D12_RESOURCE_STATE_RENDER_TARGET;
        if (FAILED(device_->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE,
            &texture, initialState, &clearValue,
            IID_PPV_ARGS(&colorTarget_))))
        {
            return false;
        }
        const auto depth = TextureDesc(DXGI_FORMAT_D24_UNORM_S8_UINT, width, height,
            D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
        const D3D12_CLEAR_VALUE depthValue{DXGI_FORMAT_D24_UNORM_S8_UINT, {1.0f, 0}};
        if (FAILED(device_->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE,
            &depth, D3D12_RESOURCE_STATE_DEPTH_WRITE, &depthValue,
            IID_PPV_ARGS(&depthTarget_))))
        {
            return false;
        }
        const D3D12_DESCRIPTOR_HEAP_DESC rtvDescription{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1,
            D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        const D3D12_DESCRIPTOR_HEAP_DESC dsvDescription{D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1,
            D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        if (FAILED(device_->CreateDescriptorHeap(&rtvDescription,
            IID_PPV_ARGS(&rtvHeap_)))
            || FAILED(device_->CreateDescriptorHeap(&dsvDescription,
                IID_PPV_ARGS(&dsvHeap_))))
        {
            return false;
        }
        rtvStride_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        device_->CreateRenderTargetView(colorTarget_.Get(), nullptr,
            rtvHeap_->GetCPUDescriptorHandleForHeapStart());
        device_->CreateDepthStencilView(depthTarget_.Get(), nullptr,
            dsvHeap_->GetCPUDescriptorHandleForHeapStart());
        if (rayTracing_ && rayUavHeap_)
        {
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
            uav.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            device_->CreateUnorderedAccessView(colorTarget_.Get(), nullptr, &uav,
                rayUavHeap_->GetCPUDescriptorHandleForHeapStart());
        }

        // readback 资源使用行跨度对齐后的大小，上传时逐行剥离 padding。
        UINT64 readbackSize = 0;
        const auto description = colorTarget_->GetDesc();
        device_->GetCopyableFootprints(&description, 0, 1, 0, nullptr, nullptr,
            nullptr, &readbackSize);
        const D3D12_HEAP_PROPERTIES readbackHeap{D3D12_HEAP_TYPE_READBACK,
            D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
        const auto readbackDescription = BufferDesc(readbackSize);
        if (FAILED(device_->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE,
            &readbackDescription, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
            IID_PPV_ARGS(&readback_))))
        {
            return false;
        }
        colorState_ = initialState;
        return true;
    }

    bool Dx12Renderer::CreateBuffer(const void* data, UINT64 size,
                                    Microsoft::WRL::ComPtr<ID3D12Resource>& buffer,
                                    std::string& error)
    {
        // 小型静态数据使用 upload heap，CPU 写入后可直接被 GPU 读取。
        const D3D12_HEAP_PROPERTIES uploadHeap{D3D12_HEAP_TYPE_UPLOAD,
            D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
        const auto description = BufferDesc(size);
        if (FAILED(device_->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE,
            &description, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
            IID_PPV_ARGS(&buffer))))
        {
            error = "DX12 几何缓冲创建失败";
            return false;
        }
        void* mapped = nullptr;
        const D3D12_RANGE range{0, 0};
        if (FAILED(buffer->Map(0, &range, &mapped)))
        {
            error = "DX12 几何缓冲映射失败";
            return false;
        }
        std::memcpy(mapped, data, static_cast<std::size_t>(size));
        buffer->Unmap(0, nullptr);
        return true;
    }

    bool Dx12Renderer::Compile(const char* source, const char* entry, const char* target,
                               Microsoft::WRL::ComPtr<ID3DBlob>& bytecode, std::string& error)
    {
        // 光栅着色器使用系统 d3dcompiler，编译错误直接返回给后端选择界面。
        Microsoft::WRL::ComPtr<ID3DBlob> diagnostics;
        const HRESULT result = D3DCompile(source, std::strlen(source), nullptr, nullptr,
            nullptr, entry, target, D3DCOMPILE_ENABLE_STRICTNESS, 0,
            &bytecode, &diagnostics);
        if (FAILED(result))
        {
            error = diagnostics ? static_cast<const char*>(diagnostics->GetBufferPointer())
                : "DX12 Shader 编译失败";
            return false;
        }
        return true;
    }

    bool Dx12Renderer::CompileRayLibrary(Microsoft::WRL::ComPtr<IDxcBlob>& library,
                                         std::string& error)
    {
        // DXC 与 d3dcompiler 分开发布。显式加载 DLL，缺少运行库时返回可读错误。
        const wchar_t* compilerDll = L"dxcompiler.dll";
        HMODULE compiler = LoadLibraryW(compilerDll);
        if (compiler == nullptr)
        {
            compiler = LoadLibraryW(L"C:\\Program Files (x86)\\Windows Kits\\10\\Redist\\D3D\\x64\\dxcompiler.dll");
        }
        if (compiler == nullptr)
        {
            error = "DXC 运行库缺失，无法编译 DXR Shader";
            return false;
        }

        Microsoft::WRL::ComPtr<IDxcUtils> utils;
        Microsoft::WRL::ComPtr<IDxcCompiler3> compilerApi;
        if (FAILED(DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&utils)))
            || FAILED(DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&compilerApi))))
        {
            error = "DXC 接口创建失败";
            return false;
        }
        Microsoft::WRL::ComPtr<IDxcBlobEncoding> source;
        if (FAILED(utils->CreateBlob(kRayShader, static_cast<UINT32>(std::strlen(kRayShader)),
            DXC_CP_UTF8, &source)))
        {
            error = "DXR Shader 源码创建失败";
            return false;
        }
        const DxcBuffer buffer{source->GetBufferPointer(), source->GetBufferSize(), DXC_CP_UTF8};
        const wchar_t* arguments[] = {L"-T", L"lib_6_3", L"-HV", L"2021", L"-O3"};
        Microsoft::WRL::ComPtr<IDxcResult> result;
        if (FAILED(compilerApi->Compile(&buffer, arguments, static_cast<UINT32>(std::size(arguments)),
            nullptr, IID_PPV_ARGS(&result))))
        {
            error = "DXR Shader 编译调用失败";
            return false;
        }
        HRESULT status = S_OK;
        result->GetStatus(&status);
        if (FAILED(status))
        {
            Microsoft::WRL::ComPtr<IDxcBlobUtf8> diagnostics;
            result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&diagnostics), nullptr);
            error = diagnostics ? diagnostics->GetStringPointer() : "DXR Shader 编译失败";
            return false;
        }
        if (FAILED(result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&library), nullptr)))
        {
            error = "DXR Shader 字节码获取失败";
            return false;
        }
        return true;
    }

    bool Dx12Renderer::BuildRayScene(const Scene& scene, std::string& error)
    {
        // 每帧把可见对象转换为 GPU 结构，确保变换和材质修改立即反映到 DXR 视口。
        std::vector<RayObjectGpu> objects;
        std::vector<RayTriangleGpu> triangles;
        for (const auto& object : scene.Objects())
        {
            if (!object.Visible())
            {
                continue;
            }
            // inverse 用于世界射线到对象空间的求交，normal 用逆转置保持法线正确。
            const auto model = Model(object);
            const auto inverse = glm::inverse(model);
            const auto normal = glm::transpose(inverse);
            const auto& material = object.Material();
            const auto& pattern = material.Pattern();
            const auto& noise = pattern.Noise();
            const float gradientRepeats = std::abs(object.GetTransform().Scale().x);
            const auto triangleOffset = static_cast<std::uint32_t>(triangles.size());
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
            const auto triangleCount = static_cast<std::uint32_t>(triangles.size())
                - triangleOffset;
            objects.push_back({
                model,
                inverse,
                normal,
                glm::vec4(object.Color(), 1.0f),
                glm::vec4(material.Ambient(), material.Diffuse(),
                    material.Specular(), material.Shininess()),
                glm::vec4(material.PbrEnabled() ? 1.0f : 0.0f, material.Metallic(),
                    material.Roughness(), 0.0f),
                glm::vec4(material.Reflective(), material.Transparency(),
                    material.RefractiveIndex(), 0.0f),
                glm::vec4(static_cast<float>(object.Type()),
                    0.0f, static_cast<float>(triangleOffset), static_cast<float>(triangleCount)),
                glm::inverse(pattern.GetTransform().Matrix()),
                pattern.GetTransform().Matrix(),
                glm::vec4(pattern.A(), gradientRepeats),
                glm::vec4(pattern.B(), noise.frequency()),
                glm::vec4(pattern.Enabled() ? 1.0f : 0.0f,
                    static_cast<float>(pattern.Type()) + 1.0f
                        + (object.Type() == ObjectType::Plane ? 4.0f : 0.0f),
                    noise.enabled() ? 1.0f : 0.0f, noise.strength())
            });
        }
        if (objects.empty())
        {
            // DXR 缓冲区不能绑定空 SRV，空场景使用一个不会命中的占位对象。
            objects.push_back({glm::mat4(1.0f), glm::mat4(1.0f), glm::mat4(1.0f),
                glm::vec4(0.0f), glm::vec4(0.0f), glm::vec4(0.0f), glm::vec4(0.0f),
                glm::vec4(0.0f),
                glm::mat4(1.0f), glm::mat4(1.0f), glm::vec4(0.0f), glm::vec4(0.0f),
                glm::vec4(0.0f)});
        }
        if (!CreateBuffer(objects.data(), objects.size() * sizeof(RayObjectGpu),
            rayObjectBuffer_, error))
        {
            return false;
        }
        const RayTriangleGpu placeholder{};
        const void* triangleData = triangles.empty() ? &placeholder : triangles.data();
        const std::size_t triangleBytes = triangles.empty()
            ? sizeof(placeholder) : triangles.size() * sizeof(RayTriangleGpu);
        return CreateBuffer(triangleData, triangleBytes, rayTriangleBuffer_, error);
    }

    void Dx12Renderer::RenderRay(const Scene& scene, const Camera& camera)
    {
        // DXR 每帧重建对象缓冲，录制 DispatchRays，再走同一条 readback 上传路径。
        if (!colorTarget_ || !readback_ || width_ <= 0 || height_ <= 0)
        {
            return;
        }
        std::string error;
        if (!BuildRayScene(scene, error))
        {
            return;
        }
        allocator_->Reset();
        commandList_->Reset(allocator_.Get(), nullptr);
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> rayList;
        if (FAILED(commandList_.As(&rayList)))
        {
            return;
        }
        if (colorState_ != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
        {
            const auto barrier = Transition(colorTarget_.Get(), colorState_,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            rayList->ResourceBarrier(1, &barrier);
            colorState_ = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        }
        const auto uav = rayUavHeap_->GetGPUDescriptorHandleForHeapStart();
        ID3D12DescriptorHeap* heaps[] = {rayUavHeap_.Get()};
        // 根参数绑定顺序必须与 CreateRayPipeline 的根签名保持一致。
        rayList->SetDescriptorHeaps(1, heaps);
        rayList->SetPipelineState1(rayState_.Get());
        rayList->SetComputeRootSignature(rayRootSignature_.Get());
        rayList->SetComputeRootDescriptorTable(0, uav);
        rayList->SetComputeRootShaderResourceView(1, rayTlas_->GetGPUVirtualAddress());
        rayList->SetComputeRootShaderResourceView(2, rayObjectBuffer_->GetGPUVirtualAddress());
        rayList->SetComputeRootShaderResourceView(3, rayTriangleBuffer_->GetGPUVirtualAddress());

        // 使用编辑器相机的正交基生成视锥射线，保持两个视口的视角一致。
        const auto forward = glm::normalize(camera.Target() - camera.Position());
        const auto right = glm::normalize(glm::cross(forward, camera.Up()));
        const auto up = glm::normalize(glm::cross(right, forward));
        // FOV 对应长边，与 CPU 和 GLSL 保持一致。
        const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
        const float halfView = std::tan(glm::radians(camera.Fov()) * 0.5f);
        const float halfWidth = halfView * std::min(1.0f, aspect);
        const float halfHeight = halfView / std::max(1.0f, aspect);
        RayCameraGpu constants{};
        constants.origin = glm::vec4(camera.Position(), 1.0f);
        constants.forward = glm::vec4(forward, 0.0f);
        constants.right = glm::vec4(right, 0.0f);
        constants.up = glm::vec4(up, 0.0f);
        const auto objectCount = std::count_if(scene.Objects().begin(), scene.Objects().end(),
            [](const SceneObject& object) { return object.Visible(); });
        constants.viewport = glm::vec4(halfWidth, halfHeight,
            static_cast<float>(std::max<std::size_t>(1, objectCount)), 0.0f);
        constants.light = glm::vec4(scene.Light().Position(), 1.0f);
        constants.intensity = glm::vec4(scene.Light().Intensity(), 1.0f);
        constants.background = glm::vec4(kCornflowerBlue[0], kCornflowerBlue[1],
            kCornflowerBlue[2], 1.0f);
        rayList->SetComputeRoot32BitConstants(4, 32, &constants, 0);

        // Shader Table 记录顺序：RayGen、Miss、ShadowMiss、HitGroup。
        D3D12_DISPATCH_RAYS_DESC dispatch{};
        const auto tableAddress = rayShaderTable_->GetGPUVirtualAddress();
        dispatch.RayGenerationShaderRecord = {tableAddress, rayRecordSize_};
        dispatch.MissShaderTable = {tableAddress + rayRecordSize_, rayRecordSize_ * 2, rayRecordSize_};
        dispatch.HitGroupTable = {tableAddress + rayRecordSize_ * 3, rayRecordSize_, rayRecordSize_};
        dispatch.Width = static_cast<UINT>(width_);
        dispatch.Height = static_cast<UINT>(height_);
        dispatch.Depth = 1;
        rayList->DispatchRays(&dispatch);
        // UAV 写入完成后转换为复制源，再复用 CPU readback 通道。
        const auto barrier = Transition(colorTarget_.Get(),
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
        rayList->ResourceBarrier(1, &barrier);
        colorState_ = D3D12_RESOURCE_STATE_COPY_SOURCE;

        D3D12_TEXTURE_COPY_LOCATION source{};
        source.pResource = colorTarget_.Get();
        source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION destination{};
        destination.pResource = readback_.Get();
        destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        const auto description = colorTarget_->GetDesc();
        device_->GetCopyableFootprints(&description, 0, 1, 0,
            &destination.PlacedFootprint, nullptr, nullptr, nullptr);
        rayList->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        rayList->Close();
        ID3D12CommandList* lists[] = {commandList_.Get()};
        queue_->ExecuteCommandLists(1, lists);
        WaitGpu();
        UploadDisplayTexture();
    }

    void Dx12Renderer::ReleaseTarget()
    {
        // 目标尺寸变化或关闭时释放与视口大小相关的资源。
        WaitGpu();
        rasterConstantBuffers_.clear();
        readback_.Reset();
        depthTarget_.Reset();
        colorTarget_.Reset();
        dsvHeap_.Reset();
        rtvHeap_.Reset();
        width_ = 0;
        height_ = 0;
        colorState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
        pixels_.clear();
    }

    void Dx12Renderer::ReleaseDevice()
    {
        Shutdown();
    }

    void Dx12Renderer::DrawGrid(const Camera& camera, const glm::mat4& view,
                                const glm::mat4& projection)
    {
        RasterConstantsGpu values{};
        values.model = glm::scale(glm::mat4(1.0f), glm::vec3(kGridExtent, 1.0f, kGridExtent));
        values.mvp = projection * view * values.model;
        values.color = glm::vec4(kCornflowerBlue[0], kCornflowerBlue[1], kCornflowerBlue[2], 1.0f);
        values.eye = glm::vec4(camera.Position(), 1.0f);

        std::array<std::uint8_t, kRasterBufferSize> bytes{};
        std::memcpy(bytes.data(), &values, sizeof(values));
        Microsoft::WRL::ComPtr<ID3D12Resource> constantBuffer;
        std::string error;
        if (!CreateBuffer(bytes.data(), bytes.size(), constantBuffer, error))
        {
            return;
        }

        // 与对象常量一起保留到 fence 完成，避免 GPU 读取已释放资源。
        rasterConstantBuffers_.push_back(constantBuffer);
        commandList_->SetPipelineState(gridPipeline_.Get());
        commandList_->SetGraphicsRootConstantBufferView(0, constantBuffer->GetGPUVirtualAddress());
        commandList_->IASetVertexBuffers(0, 1, &plane_.vertexView);
        commandList_->IASetIndexBuffer(&plane_.indexView);
        commandList_->DrawIndexedInstanced(plane_.indexCount, 1, 0, 0, 0);
    }

    void Dx12Renderer::DrawObject(const SceneObject& object, const Scene& scene,
                                  const Camera& camera, const glm::mat4& view,
                                  const glm::mat4& projection)
    {
        // 每个对象使用独立的常量缓冲，避免录制多个 Draw 后数据互相覆盖。
        const auto model = Model(object);
        const auto mvp = projection * view * model;
        const auto& pattern = object.Material().Pattern();
        const auto& material = object.Material();
        const auto& noise = pattern.Noise();
        const float gradientRepeats = std::abs(object.GetTransform().Scale().x);
        RasterConstantsGpu values{
            mvp,
            model,
            glm::vec4(object.Color(), object.Id() == scene.SelectedId() ? 1.0f : 0.0f),
            glm::vec4(material.Ambient(), material.Diffuse(), material.Specular(),
                material.Shininess()),
            glm::vec4(material.PbrEnabled() ? 1.0f : 0.0f, material.Metallic(),
                material.Roughness(), 0.0f),
            glm::vec4(scene.Light().Position(), 1.0f),
            glm::vec4(scene.Light().Intensity(), 1.0f),
            glm::vec4(camera.Position(), 0.0f),
            glm::inverse(pattern.GetTransform().Matrix()),
            pattern.GetTransform().Matrix(),
            glm::vec4(pattern.A(), gradientRepeats),
            glm::vec4(pattern.B(), noise.frequency()),
            glm::vec4(pattern.Enabled() ? 1.0f : 0.0f,
                static_cast<float>(pattern.Type()) + 1.0f
                    + (object.Type() == ObjectType::Plane ? 4.0f : 0.0f),
                noise.enabled() ? 1.0f : 0.0f, noise.strength())
        };

        std::array<std::uint8_t, kRasterBufferSize> bytes{};
        std::memcpy(bytes.data(), &values, sizeof(values));
        Microsoft::WRL::ComPtr<ID3D12Resource> constantBuffer;
        std::string error;
        if (!CreateBuffer(bytes.data(), bytes.size(), constantBuffer, error))
        {
            return;
        }
        rasterConstantBuffers_.push_back(constantBuffer);

        const Mesh* mesh = nullptr;
        if (object.Type() == ObjectType::Sphere)
        {
            mesh = &sphere_;
        }
        else if (object.Type() == ObjectType::Plane)
        {
            mesh = &plane_;
        }
        else if (object.Type() == ObjectType::Cube)
        {
            mesh = &cube_;
        }
        else
        {
            auto& cached = objectMeshes_[object.Id()];
            // 场景切换会复用 ID，模型路径变化时重建 GPU 缓冲。
            if (cached.modelPath != object.ModelPath()
                || cached.source.lock() != object.Geometry())
            {
                cached = {};
                cached.source = object.Geometry();
            }

            if (!cached.vertexBuffer)
            {
                std::string meshError;
                if (!CreateObjectMesh(object, cached, meshError))
                {
                    return;
                }
            }
            mesh = &cached;
        }
        commandList_->SetGraphicsRootConstantBufferView(0,
            constantBuffer->GetGPUVirtualAddress());
        commandList_->IASetVertexBuffers(0, 1, &mesh->vertexView);
        commandList_->IASetIndexBuffer(&mesh->indexView);
        commandList_->DrawIndexedInstanced(mesh->indexCount, 1, 0, 0, 0);
    }

    void Dx12Renderer::UploadDisplayTexture()
    {
        // readback 行跨度通常大于 width * 4，必须逐行复制到紧凑像素数组。
        D3D12_TEXTURE_COPY_LOCATION location{};
        location.pResource = readback_.Get();
        location.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        const auto description = colorTarget_->GetDesc();
        device_->GetCopyableFootprints(&description, 0, 1, 0,
            &location.PlacedFootprint, nullptr, nullptr, nullptr);

        // 最后一行可能没有尾部填充，按实际缓冲区大小映射，避免 Map 越界。
        const D3D12_RANGE range{0, static_cast<SIZE_T>(readback_->GetDesc().Width)};
        void* mapped = nullptr;
        if (FAILED(readback_->Map(0, &range, &mapped)))
        {
            return;
        }
        const auto rowSize = static_cast<std::size_t>(width_) * 4;
        for (int row = 0; row < height_; ++row)
        {
            std::memcpy(pixels_.data() + static_cast<std::size_t>(row) * rowSize,
                static_cast<const std::uint8_t*>(mapped)
                    + static_cast<std::size_t>(row) * location.PlacedFootprint.Footprint.RowPitch,
                rowSize);
        }
        readback_->Unmap(0, nullptr);

        // 这里是 DX12 到现有 ImGui/OpenGL 显示链路的唯一桥接点。
        glBindTexture(GL_TEXTURE_2D, displayTexture_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width_, height_, GL_RGBA,
            GL_UNSIGNED_BYTE, pixels_.data());
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    void Dx12Renderer::WaitGpu()
    {
        // 提交 fence 并同步等待，保证下一次重建或映射不会读到未完成的数据。
        if (!queue_ || !fence_ || fenceEvent_ == nullptr)
        {
            return;
        }
        ++fenceValue_;
        queue_->Signal(fence_.Get(), fenceValue_);
        if (fence_->GetCompletedValue() < fenceValue_)
        {
            fence_->SetEventOnCompletion(fenceValue_, fenceEvent_);
            WaitForSingleObject(fenceEvent_, INFINITE);
        }
    }

    glm::mat4 Dx12Renderer::Model(const SceneObject& object)
    {
        return scene_editor::Model(object);
    }
}
