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
TextureCube<float4> IblSky : register(t3);
TextureCube<float4> IblDiffuse : register(t4);
TextureCube<float4> IblSpecular : register(t5);
Texture2D<float4> IblBrdf : register(t6);
SamplerState IblSampler : register(s0);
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
    float4 lightDirection;
    float4 background;
    float4 iblData;
    float4 iblRotation;
};

// 类型编号与 SceneTypes.h 的 ObjectType 一致。
static const float kCubeType = 2.0;
static const float kMeshType = 3.0;
// 与 GLSL 使用相同的世界空间偏移，避免接触处反射和阴影错位。
static const float kRayEpsilon = 0.0001;
static const float kDirectionalLight = 1.0;
static const float kSpotLight = 2.0;
static const float kRayLimit = 1e30;
static const int kMaxShadowLayers = 16;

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

float LightVisibility(float3 origin, float3 direction, float remaining)
{
    // 逐层累计透射率，点光和聚光只查询到灯位置。
    float visibility = 1.0;
    for (int layer = 0; layer < kMaxShadowLayers && remaining > kRayEpsilon; ++layer)
    {
        uint index;
        float distance;
        float3 normal;
        if (!SceneHit(origin, direction, index, distance, normal) || distance >= remaining)
        {
            break;
        }

        visibility *= saturate(Objects[index].optical.y);
        if (visibility <= 0.0)
        {
            return 0.0;
        }

        const float advance = distance + kRayEpsilon;
        origin += direction * advance;
        remaining -= advance;
    }
    return visibility;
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

float3 RotateEnvironment(float3 direction)
{
    const float c = cos(iblRotation.x);
    const float s = sin(iblRotation.x);
    return float3(c * direction.x - s * direction.z, direction.y,
        s * direction.x + c * direction.z);
}

float3 EnvironmentColor(RayObject object, float3 baseColor, float3 normal, float3 eye)
{
    const float metallic = object.pbr.x > 0.5 ? saturate(object.pbr.y) : 0.0;
    const float roughness = object.pbr.x > 0.5 ? clamp(object.pbr.z, 0.04, 1.0)
        : clamp(sqrt(2.0 / (object.material.w + 2.0)), 0.04, 1.0);
    const float3 f0 = lerp(float3(0.04, 0.04, 0.04), baseColor, metallic);
    const float3 reflection = RotateEnvironment(reflect(-eye, normal));
    const float2 brdf = IblBrdf.SampleLevel(IblSampler,
        float2(max(dot(normal, eye), 0.0), roughness), 0).rg;
    const float scale = iblData.z * exp2(iblData.w);
    const float3 diffuse = IblDiffuse.SampleLevel(IblSampler, RotateEnvironment(normal), 0).rgb
        * baseColor * (1.0 - metallic) * scale;
    const float3 specular = IblSpecular.SampleLevel(IblSampler, reflection, roughness * 8.0).rgb
        * (f0 * brdf.x + brdf.y) * scale;
    return diffuse + specular;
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

float3 TraceSurface(RayObject object, float3 hitPoint, float3 normal, float3 eye)
{
    const bool directional = lightPosition.w == kDirectionalLight;
    const float3 toLight = lightPosition.xyz - hitPoint;
    const float lightDistance = directional ? kRayLimit : length(toLight);
    const float3 toLightDir = directional ? -lightDirection.xyz
        : toLight / max(lightDistance, kRayEpsilon);
    const float diffuse = max(dot(normal, toLightDir), 0.0);
    const float cone = lightPosition.w == kSpotLight
        ? smoothstep(lightDirection.w, lightIntensity.w, dot(-toLightDir, lightDirection.xyz))
        : 1.0;
    const float3 baseColor = object.patternData.x > 0.5
        ? PatternColor(object, hitPoint) : object.color.rgb;
    float3 color = baseColor * object.material.x;
    if (diffuse > 0.0 && cone > 0.0 && lightDistance > kRayEpsilon)
    {
        const float visibility = cone * LightVisibility(hitPoint + normal * kRayEpsilon,
            toLightDir, lightDistance);
        if (object.pbr.x > 0.5)
        {
            color = PbrColor(object, baseColor, normal, eye, toLightDir, visibility);
        }
        else
        {
            const float3 reflectedLight = reflect(-toLightDir, normal);
            const float specular = pow(max(dot(reflectedLight, eye), 0.0),
                max(object.material.w, 0.001));
            color += (baseColor * object.material.y * diffuse + object.material.z * specular)
                * visibility;
        }
    }
    color *= lightIntensity.rgb;
    if (iblData.x > 0.5)
    {
        color += EnvironmentColor(object, baseColor, normal, eye);
    }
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
    // 反射与折射共享场景的弹射上限。深度优先遍历只保存待处理分支。
    static const uint kMaxTracePaths = 64;
    TracePath paths[kMaxTracePaths];
    paths[0].origin = origin;
    paths[0].direction = direction;
    paths[0].throughput = 1.0;
    paths[0].ior = currentIor;
    paths[0].depth = depth;
    uint pathCount = 1;
    float3 color = 0.0;

    while (pathCount > 0)
    {
        const TracePath path = paths[--pathCount];
        uint index;
        float distance;
        float3 normal;
        if (!SceneHit(path.origin, path.direction, index, distance, normal))
        {
            const float3 missColor = (iblData.x > 0.5 && iblData.y > 0.5) ? IblSky.SampleLevel(IblSampler, RotateEnvironment(path.direction), 0).rgb * iblData.z * exp2(iblData.w) : background.rgb;
            color += path.throughput * missColor;
            continue;
        }
        RayObject object = Objects[index];
        const float3 hitPoint = path.origin + path.direction * distance;
        const bool inside = dot(normal, path.direction) > 0.0;
        normal = inside ? -normal : normal;
        const float3 surfaceColor = TraceSurface(object, hitPoint, normal, -path.direction);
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
        // Phong 保留书中的叠加规则，PBR 才扣除反射和透射占用的表面权重。
        const float surfaceWeight = object.pbr.x > 0.5
            ? max(0.0, 1.0 - reflectionWeight - refractionWeight) : 1.0;
        color += path.throughput * surfaceColor * surfaceWeight;
        if (path.depth >= uint(cameraViewport.w))
        {
            continue;
        }
        if (reflectionWeight > 0.0 && pathCount < kMaxTracePaths)
        {
            paths[pathCount].origin = hitPoint + normal * kRayEpsilon;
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
            paths[pathCount].origin = hitPoint - normal * kRayEpsilon;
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
    ray.TMin = kRayEpsilon;
    ray.TMax = 1000.0;
    TraceRay(Scene, RAY_FLAG_NONE, 0xff, 0, 1, 0, ray, payload);
    // 在线性空间完成路径累加，写入显示纹理时与 GLSL 使用相同伽马。
    const float gamma = 2.2;
    const float3 displayColor = iblData.x > 0.5
        ? pow(payload.color.rgb / (1.0 + payload.color.rgb), 1.0 / gamma)
        : pow(saturate(payload.color.rgb), 1.0 / gamma);
    Output[pixel] = float4(displayColor, 1.0);
}

[shader("miss")]
void Miss(inout RayPayload payload)
{
    float3 value = background.rgb;
    if (iblData.x > 0.5 && iblData.y > 0.5)
    {
        value = IblSky.SampleLevel(IblSampler,
            RotateEnvironment(WorldRayDirection()), 0).rgb * iblData.z * exp2(iblData.w);
    }
    payload.color = float4(value, 1.0);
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
