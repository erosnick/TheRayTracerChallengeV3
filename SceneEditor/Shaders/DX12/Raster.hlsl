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
    float4 uShadow;
    float4 uIblData;
    float4 uIblRotation;
    float4 uSkyPass;
    float4x4 uInverseViewProjection;
    // 顺序和含义须与 C++ RasterConstantsGpu 一致。
    float4x4 uReflectionViewProjection;
    // optical 的 x/y/z/w 分别是权重、平面开关、Cubemap 开关和捕获通道。
    float4 uOptical;
    float4 uClipPlane;
    float4 uLightDirection;
    float4x4 uDirectionalShadow;
};

static const float kDirectionalLight = 1.0;
static const float kSpotLight = 2.0;

TextureCube<float> uShadowMap : register(t0);
TextureCube<float4> uIblSky : register(t1);
TextureCube<float4> uIblDiffuse : register(t2);
TextureCube<float4> uIblSpecular : register(t3);
Texture2D<float4> uIblBrdf : register(t4);
// 反射 SRV 紧接 IBL 描述符，保持 CPU 端偏移一致。
Texture2D<float4> uPlaneReflection : register(t5);
TextureCube<float4> uCubeReflection : register(t6);
SamplerState uShadowSampler : register(s0);
SamplerState uIblSampler : register(s1);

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

VertexOutput VSMain(VertexInput input, uint vertexId : SV_VertexID)
{
    // 顶点位置在裁剪空间输出，世界位置和法线传给像素着色器计算光照。
    VertexOutput output;
    if (uSkyPass.x > 0.5)
    {
        const float2 points[3] = {float2(-1.0, -1.0), float2(3.0, -1.0), float2(-1.0, 3.0)};
        const float2 ndc = points[vertexId];
        const float4 world = mul(uInverseViewProjection, float4(ndc, 1.0, 1.0));
        output.position = float4(ndc.x, -ndc.y, 0.0, 1.0);
        // 先插值相机射线，再在像素中归一化。
        output.worldPosition = world.xyz / world.w - uEye.xyz;
        output.normal = float3(0.0, 1.0, 0.0);
        output.objectPosition = 0.0;
        return output;
    }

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

static const float kClipEpsilon = 0.001;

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

// Cubemap 面坐标与三个 API 的方向采样约定一致。
void shadowBasis(float3 direction, out float3 faceAxis, out float3 uAxis, out float3 vAxis)
{
    float3 magnitude = abs(direction);
    if (magnitude.x >= magnitude.y && magnitude.x >= magnitude.z)
    {
        float side = sign(direction.x);
        faceAxis = float3(side, 0, 0);
        uAxis = float3(0, 0, -side);
        vAxis = float3(0, -1, 0);
    }
    else if (magnitude.y >= magnitude.z)
    {
        float side = sign(direction.y);
        faceAxis = float3(0, side, 0);
        uAxis = float3(1, 0, 0);
        vAxis = float3(0, 0, side);
    }
    else
    {
        float side = sign(direction.z);
        faceAxis = float3(0, 0, side);
        uAxis = float3(side, 0, 0);
        vAxis = float3(0, -1, 0);
    }
}

// 将方向对齐到实际采样的 Cubemap 像素中心，避免最近点量化造成距离误差。
float3 shadowTexelRay(float3 direction, float resolution)
{
    float3 faceAxis, uAxis, vAxis;
    shadowBasis(direction, faceAxis, uAxis, vAxis);
    float2 uv = float2(dot(direction, uAxis), dot(direction, vAxis)) / dot(direction, faceAxis);
    float2 cell = clamp(floor((uv * 0.5 + 0.5) * resolution), float2(0, 0), float2(resolution - 1.0, resolution - 1.0));
    uv = (cell + 0.5) * (2.0 / resolution) - 1.0;
    return normalize(faceAxis + uv.x * uAxis + uv.y * vAxis);
}

// 二次 B 样条权重使 3×3 PCF 随亚像素位置连续变化。
float3 shadowWeights(float fraction)
{
    float left = 0.5 - fraction;
    float right = 0.5 + fraction;
    return float3(0.5 * left * left, 0.75 - fraction * fraction, 0.5 * right * right);
}

// 每个 PCF 样本与接收三角形的切平面比较，只保留浮点误差偏移。
// +X 面保存正交深度。采样坐标按 Cubemap 轴约定换算。
float DirectionalVisibility(float3 worldPoint, float3 normal)
{
    const float kDepthBias = 0.00004;
    float3 ndc = mul(uDirectionalShadow, float4(worldPoint, 1.0)).xyz;
    if (any(abs(ndc) > 1.0))
    {
        return 1.0;
    }

    float3x3 rows = (float3x3)uDirectionalShadow;
    float3 projectedNormal;
    for (int axis = 0; axis < 3; ++axis)
    {
        projectedNormal[axis] = dot(rows[axis], normal) / dot(rows[axis], rows[axis]);
    }
    float2 slope = abs(projectedNormal.z) > 0.00001
        ? -projectedNormal.xy / projectedNormal.z : float2(0.0, 0.0);
    float texel = 2.0 / uShadow.z;
    float2 center = floor((ndc.xy + 1.0) / texel) * texel + 0.5 * texel - 1.0;
    float visible = 0.0;
    const int kRadius = 1;
    for (int y = -kRadius; y <= kRadius; ++y)
    {
        for (int x = -kRadius; x <= kRadius; ++x)
        {
            float2 uv = clamp(center + float2(x, y) * texel, -1.0 + 0.5 * texel, 1.0 - 0.5 * texel);
            float depth = uShadowMap.SampleLevel(uShadowSampler, float3(1.0, -uv.y, -uv.x), 0);
            float receiver = (ndc.z + dot(slope, uv - ndc.xy)) * 0.5 + 0.5;
            visible += receiver - kDepthBias <= depth ? 1.0 : 0.0;
        }
    }
    return visible / float((2 * kRadius + 1) * (2 * kRadius + 1));
}

float ShadowVisibility(float3 worldPosition, float3 normal)
{
    float3 receiverNormal = normalize(cross(ddx(worldPosition), ddy(worldPosition)));
    float3 normalDx = ddx(normal), normalDy = ddy(normal);
    const float kFlatNormalEpsilon = 0.0000000001;
    // 平面法线无需差分，避免世界坐标差分误差在掠射角被放大。
    if (dot(normalDx, normalDx) + dot(normalDy, normalDy) < kFlatNormalEpsilon)
    {
        receiverNormal = normal;
    }
    if (!(uShadow.x > 0.5))
    {
        return 1.0;
    }
    if (uLightPosition.w == kDirectionalLight)
    {
        return DirectionalVisibility(worldPosition, receiverNormal);
    }
    float3 delta = worldPosition - uLightPosition.xyz;
    float distanceToLight = length(delta);
    if (distanceToLight <= uShadow.w || distanceToLight >= uShadow.y)
    {
        return 1.0;
    }
    float texelAngle = (2.0 / uShadow.z);
    float resolution = 2.0 / texelAngle;
    float3 faceAxis, uAxis, vAxis;
    shadowBasis(delta, faceAxis, uAxis, vAxis);
    float2 uv = float2(dot(delta, uAxis), dot(delta, vAxis)) / dot(delta, faceAxis);
    float2 texel = (uv * 0.5 + 0.5) * resolution;
    float2 cell = floor(texel);
    float2 fraction = texel - cell - 0.5;
    float3 weightsX = shadowWeights(fraction.x);
    float3 weightsY = shadowWeights(fraction.y);
    float planeOffset = dot(receiverNormal, delta);
    const float kParallelEpsilon = 0.00001;
    const float kRelativeBias = 0.0001;
    const float kMinBias = 0.00001;
    const int kRadius = 1;
    float visible = 0.0;
    float samples = 0.0;
    for (int y = -kRadius; y <= kRadius; ++y)
    {
        for (int x = -kRadius; x <= kRadius; ++x)
        {
            float2 sampleUv = (cell + float2(x, y) + 0.5) * texelAngle - 1.0;
            float3 sampleDirection = shadowTexelRay(faceAxis
                + sampleUv.x * uAxis + sampleUv.y * vAxis, resolution);
            float denominator = dot(receiverNormal, sampleDirection);
            if (abs(denominator) < kParallelEpsilon)
            {
                continue;
            }
            float receiverDepth = planeOffset / denominator;
            if (receiverDepth <= 0.0)
            {
                continue;
            }
            float depth = uShadowMap.SampleLevel(uShadowSampler, sampleDirection, 0) * uShadow.y;
            float bias = max(kMinBias, receiverDepth * kRelativeBias);
            float weight = weightsX[x + kRadius] * weightsY[y + kRadius];
            visible += depth >= uShadow.y || receiverDepth - bias <= depth ? weight : 0.0;
            samples += weight;
        }
    }
    return samples > 0.0 ? visible / samples : 1.0;
}

float3 PbrColor(float3 baseColor, float3 normal, float3 eye, float3 light, float visibility)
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
    return baseColor * uMaterial.x + (diffuse + specular) * normalDotLight * visibility;
}

float3 RotateEnvironment(float3 direction)
{
    const float c = cos(uIblRotation.x);
    const float s = sin(uIblRotation.x);
    return float3(c * direction.x - s * direction.z, direction.y,
        s * direction.x + c * direction.z);
}

float3 EnvironmentColor(float3 baseColor, float3 normal, float3 eye)
{
    const float metallic = uPbr.x > 0.5 ? saturate(uPbr.y) : 0.0;
    const float roughness = uPbr.x > 0.5 ? clamp(uPbr.z, 0.04, 1.0)
        : clamp(sqrt(2.0 / (uMaterial.w + 2.0)), 0.04, 1.0);
    const float3 f0 = lerp(float3(0.04, 0.04, 0.04), baseColor, metallic);
    const float3 reflection = RotateEnvironment(reflect(-eye, normal));
    const float2 brdf = uIblBrdf.Sample(uIblSampler,
        float2(max(dot(normal, eye), 0.0), roughness)).rg;
    const float intensity = uIblData.z * exp2(uIblData.w);
    const float3 diffuse = uIblDiffuse.Sample(uIblSampler, RotateEnvironment(normal)).rgb
        * baseColor * (1.0 - metallic) * intensity;
    const float3 specular = uIblSpecular.SampleLevel(uIblSampler, reflection, roughness * 8.0).rgb
        * (f0 * brdf.x + brdf.y) * intensity;
    return diffuse + specular;
}

float4 GridColor(float3 worldPosition)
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
    return float4(grid, gridLine * fade * 0.58);
}

float4 PSMain(VertexOutput input) : SV_TARGET
{
    if (uSkyPass.x > 0.5)
    {
        const float3 environment = uIblSky.Sample(uIblSampler,
            RotateEnvironment(normalize(input.worldPosition))).rgb
            * uIblData.z * exp2(uIblData.w);
        return float4(pow(environment / (1.0 + environment), 1.0 / 2.2), 1.0);
    }
    // 裁剪平面与输入位置都在世界空间，反射捕获只保留目标一侧。
    if (uOptical.w > 0.5 && dot(uClipPlane, float4(input.worldPosition, 1.0)) < -kClipEpsilon)
    {
        discard;
    }
    if (uEye.w > 0.5)
    {
        // 网格颜色已处于显示空间，无需再做材质光照或伽马编码。
        return GridColor(input.worldPosition);
    }

    // DX12 光栅后端复用编辑器材质参数，并在输出前做一次伽马校正。
    float3 normal = normalize(input.normal);
    float3 eye = normalize(uEye.xyz - input.worldPosition);
    normal = dot(normal, eye) < 0.0 ? -normal : normal;
    float3 light = uLightPosition.w == kDirectionalLight
        ? -uLightDirection.xyz : normalize(uLightPosition.xyz - input.worldPosition);
    float cone = uLightPosition.w == kSpotLight
        ? smoothstep(uLightDirection.w, uIntensity.w, dot(uLightDirection.xyz, -light)) : 1.0;
    float diffuse = max(dot(normal, light), 0.0);
    float3 reflected = reflect(-light, normal);
    float specular = pow(max(dot(reflected, eye), 0.0), max(uMaterial.w, 0.001));
    const bool patternEnabled = uPatternData.x > 0.5;
    const bool selected = uColor.w > 0.5;
    const float3 baseColor = patternEnabled ? PatternColor(input.objectPosition) : uColor.rgb;
    float visibility = ShadowVisibility(input.worldPosition, normal) * cone;
    float3 color = uPbr.x > 0.5
        ? PbrColor(baseColor, normal, eye, light, visibility)
        : baseColor * (uMaterial.x + uMaterial.y * diffuse * visibility);
    if (uPbr.x <= 0.5 && diffuse > 0.0)
    {
        color += uMaterial.z * specular * visibility;
    }
    color *= uIntensity.rgb;
    if (uIblData.x > 0.5)
    {
        color += EnvironmentColor(baseColor, normal, eye);
    }
    // 在线性颜色空间混合反射，再由下方路径统一做色调映射和伽马校正。
    const float reflective = saturate(uOptical.x);
    if (uOptical.y > 0.5)
    {
        // 把世界坐标投到镜像相机，再以 UV 读取平面反射。
        const float4 reflectionPosition = mul(uReflectionViewProjection,
            float4(input.worldPosition, 1.0));
        const float2 uv = reflectionPosition.xy / reflectionPosition.w * 0.5 + 0.5;
        if (reflectionPosition.w > 0.0 && all(uv >= 0.0) && all(uv <= 1.0))
        {
            color = lerp(color, uPlaneReflection.Sample(uIblSampler, uv).rgb, reflective);
        }
    }
    if (uOptical.z > 0.5)
    {
        // 球面用视线反射方向采样动态 Cubemap。
        color = lerp(color,
            uCubeReflection.Sample(uIblSampler, reflect(-eye, normal)).rgb, reflective);
    }
    if (uOptical.w <= 0.5)
    {
        color = uIblData.x > 0.5
            ? pow(color / (1.0 + color), 1.0 / 2.2)
            : pow(saturate(color), 1.0 / 2.2);
    }

    // 与 OpenGL 视口一致，在伽马校正后叠加选中高亮。
    if (selected)
    {
        const float3 highlight = float3(1.0, 0.69, 0.15);
        const float rim = 1.0 - smoothstep(0.0, 0.32, dot(eye, normal));
        color = lerp(color, highlight, lerp(0.27, 1.0, rim));
    }
    return float4(color, 1.0);
}

// 方向光写投影深度。点光源和聚光灯写径向深度。
float ShadowPS(VertexOutput input) : SV_DEPTH
{
    return uLightPosition.w == kDirectionalLight ? input.position.z
        : length(input.worldPosition - uLightPosition.xyz) / uShadow.y;
}
