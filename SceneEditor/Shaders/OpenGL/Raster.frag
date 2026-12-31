#version 450 core
in vec3 vNormal;
in vec3 vWorldPosition;
uniform mat4 uInverseModel;
uniform mat4 uInversePattern;
uniform bool uPlane;
uniform int uPatternType;
uniform vec3 uPatternA;
uniform vec3 uPatternB;
uniform float uGradientOffset;
uniform float uGradientRepeats;
uniform mat4 uGradientTransform;
uniform vec4 uPerlin;
uniform vec3 uColor;
uniform bool uSelected;
uniform bool uGrid;
uniform vec3 uLight;
uniform int uLightType;
uniform vec4 uLightDirection;
uniform float uInnerCone;
uniform mat4 uDirectionalShadow;
const int kDirectionalLight = 1;
const int kSpotLight = 2;
uniform vec3 uIntensity;
uniform vec3 uEye;
uniform vec4 uMaterial;
uniform vec4 uPbr;
uniform mat4 uReflectionViewProjection;
uniform sampler2D uReflectionTexture;
uniform bool uReflectionEnabled;
uniform bool uReflectionPass;
uniform float uReflective;
uniform vec4 uClipPlane;
uniform bool uClipEnabled;
uniform samplerCube uCubeReflectionTexture;
uniform bool uCubeReflectionEnabled;
uniform samplerCube uShadowMap;
uniform bool uShadowEnabled;
uniform float uShadowFar;
uniform float uShadowTexel;
uniform float uShadowNear;
uniform vec4 uIblData;
uniform float uIblRotation;
uniform samplerCube uIblSky;
uniform samplerCube uIblDiffuse;
uniform samplerCube uIblSpecular;
uniform sampler2D uIblBrdf;
uniform bool uSkyPass;
uniform mat4 uInverseViewProjection;
out vec4 outColor;

vec3 rotateEnv(vec3 direction)
{
    float c = cos(uIblRotation);
    float s = sin(uIblRotation);
    return vec3(c * direction.x - s * direction.z, direction.y,
        s * direction.x + c * direction.z);
}

vec2 envUv(vec3 direction)
{
    return vec2(atan(direction.z, direction.x) / 6.28318530718 + 0.5,
        acos(clamp(direction.y, -1.0, 1.0)) / 3.14159265359);
}

vec3 environmentColor(vec3 baseColor, vec3 normal, vec3 eye)
{
    const float metallic = uPbr.x > 0.5 ? clamp(uPbr.y, 0.0, 1.0) : 0.0;
    const float roughness = uPbr.x > 0.5 ? clamp(uPbr.z, 0.04, 1.0)
        : clamp(sqrt(2.0 / (uMaterial.w + 2.0)), 0.04, 1.0);
    const vec3 reflection = rotateEnv(reflect(-eye, normal));
    const float albedo = uIblData.z * exp2(uIblData.w);
    const vec3 f0 = mix(vec3(0.04), baseColor, metallic);
    const vec2 brdf = texture(uIblBrdf, vec2(max(dot(normal, eye), 0.0), roughness)).rg;
    const vec3 diffuse = texture(uIblDiffuse, rotateEnv(normal)).rgb
        * baseColor * (1.0 - metallic) * albedo;
    const vec3 specular = textureLod(uIblSpecular, reflection, roughness * 8.0).rgb
        * (f0 * brdf.x + brdf.y) * albedo;
    return diffuse + specular;
}

float perlinFade(float t)
{
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}
const int p[256] = int[256](151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,
        140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,247,120,234,75,0,26,197,
        62,94,252,219,203,117,35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,
        168,68,175,74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,
        133,230,220,105,92,41,55,46,245,40,244,102,143,54,65,25,63,161,1,216,80,73,
        209,76,132,187,208,89,18,169,200,196,135,130,116,188,159,86,164,100,109,198,
        173,186,3,64,52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,207,
        206,59,227,47,16,58,17,182,189,28,42,223,183,170,213,119,248,152,2,44,154,
        163,70,221,153,101,155,167,43,172,9,129,22,39,253,19,98,108,110,79,113,224,
        232,178,185,112,104,218,246,97,228,251,34,242,193,238,210,144,12,191,179,
        162,241,81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,184,84,
        204,176,115,121,50,45,127,4,150,254,138,236,205,93,222,114,67,29,24,72,243,
        141,128,195,78,66,215,61,156,180);
int perlinPerm(int i)
{
    return p[(i % 256 + 256) % 256];
}
float perlinGradient(int h, vec3 d)
{
    int n = h & 15;
    float u = n < 8 ? d.x : d.y;
    float v = n < 4 ? d.y : (n == 12 || n == 14 ? d.x : d.z);
    return ((n & 1) != 0 ? -u : u) + ((n & 2) != 0 ? -v : v);
}
float perlinNoise(vec3 p)
{
    ivec3 cell = ivec3(floor(p));
    vec3 d = fract(p);
    vec3 f = vec3(perlinFade(d.x), perlinFade(d.y), perlinFade(d.z));
    float value[2][2][2];
    for (int z = 0; z < 2; ++z)
    {
        for (int y = 0; y < 2; ++y)
        {
            for (int x = 0; x < 2; ++x)
            {
                int h = perlinPerm(perlinPerm(perlinPerm(cell.x + x) + cell.y + y) + cell.z + z);
                value[x][y][z] = perlinGradient(h, d - vec3(x, y, z));
            }
        }
    }
    float x00 = mix(value[0][0][0], value[1][0][0], f.x);
    float x10 = mix(value[0][1][0], value[1][1][0], f.x);
    float x01 = mix(value[0][0][1], value[1][0][1], f.x);
    float x11 = mix(value[0][1][1], value[1][1][1], f.x);
    return mix(mix(x00, x10, f.y), mix(x01, x11, f.y), f.z);
}
vec3 perlinPoint(vec3 point)
{
    if (uPerlin.x < 0.5 || uPerlin.y == 0.0)
    {
        return point;
    }
    vec3 samplePoint = point * uPerlin.z;
    return point + vec3(perlinNoise(samplePoint),
        perlinNoise(samplePoint + vec3(0.0, 0.0, 151.0)),
        perlinNoise(samplePoint + vec3(0.0, 0.0, 160.0))) * uPerlin.y;
}

vec3 patternColor()
{
    vec3 objectPoint = (uInverseModel * vec4(vWorldPosition, 1.0)).xyz;
    if (uPlane)
    {
        objectPoint.y = 0.0;
    }
    vec3 point = (uInversePattern * vec4(objectPoint, 1.0)).xyz;
    if (uPlane)
    {
        point.y = 0.0;
    }
    point = perlinPoint(point);
    if (uPatternType == 1)
    {
        return mod(floor(point.x), 2.0) == 0.0 ? uPatternA : uPatternB;
    }
    if (uPatternType == 2)
    {
        vec4 gradientPoint = uGradientTransform
            * vec4(objectPoint + vec3(uGradientOffset, 0.0, 0.0), 1.0);
        gradientPoint.xyz = perlinPoint(gradientPoint.xyz);
        return mix(uPatternA, uPatternB, fract(gradientPoint.x * uGradientRepeats));
    }
    if (uPatternType == 3)
    {
        float radius = length(point.xz);
        return mod(floor(radius), 2.0) == 0.0 ? uPatternA : uPatternB;
    }

    float cell = floor(point.x) + floor(point.y) + floor(point.z);
    return mod(cell, 2.0) == 0.0 ? uPatternA : uPatternB;
}

vec4 gridColor()
{
    vec2 p = vWorldPosition.xz;
    vec2 pixel = max(fwidth(p), vec2(0.0001));
    vec2 edge = abs(fract(p + 0.5) - 0.5) / pixel;
    float line = 1.0 - smoothstep(0.0, 1.0, min(edge.x, edge.y));
    vec3 grid = vec3(0.24, 0.29, 0.35) * line;
    grid = mix(grid, vec3(0.65, 0.26, 0.24), 1.0 - smoothstep(0.0, 1.4, abs(p.y) / pixel.y));
    grid = mix(grid, vec3(0.23, 0.43, 0.78), 1.0 - smoothstep(0.0, 1.4, abs(p.x) / pixel.x));
    float fade = 1.0 - smoothstep(4.0, 28.0, distance(uEye, vWorldPosition));
    return vec4(grid, line * fade * 0.58);
}

vec3 fresnelSchlick(float viewDotHalf, vec3 f0)
{
    return f0 + (vec3(1.0) - f0) * pow(1.0 - viewDotHalf, 5.0);
}

// Cubemap 面坐标与三个 API 的方向采样约定一致。
void shadowBasis(vec3 direction, out vec3 faceAxis, out vec3 uAxis, out vec3 vAxis)
{
    vec3 magnitude = abs(direction);
    if (magnitude.x >= magnitude.y && magnitude.x >= magnitude.z)
    {
        float side = sign(direction.x);
        faceAxis = vec3(side, 0, 0);
        uAxis = vec3(0, 0, -side);
        vAxis = vec3(0, -1, 0);
    }
    else if (magnitude.y >= magnitude.z)
    {
        float side = sign(direction.y);
        faceAxis = vec3(0, side, 0);
        uAxis = vec3(1, 0, 0);
        vAxis = vec3(0, 0, side);
    }
    else
    {
        float side = sign(direction.z);
        faceAxis = vec3(0, 0, side);
        uAxis = vec3(side, 0, 0);
        vAxis = vec3(0, -1, 0);
    }
}

// 将方向对齐到实际采样的 Cubemap 像素中心，避免最近点量化造成距离误差。
vec3 shadowTexelRay(vec3 direction, float resolution)
{
    vec3 faceAxis, uAxis, vAxis;
    shadowBasis(direction, faceAxis, uAxis, vAxis);
    vec2 uv = vec2(dot(direction, uAxis), dot(direction, vAxis)) / dot(direction, faceAxis);
    vec2 cell = clamp(floor((uv * 0.5 + 0.5) * resolution), vec2(0), vec2(resolution - 1.0));
    uv = (cell + 0.5) * (2.0 / resolution) - 1.0;
    return normalize(faceAxis + uv.x * uAxis + uv.y * vAxis);
}

// 二次 B 样条权重使 3×3 PCF 随亚像素位置连续变化。
vec3 shadowWeights(float fraction)
{
    float left = 0.5 - fraction;
    float right = 0.5 + fraction;
    return vec3(0.5 * left * left, 0.75 - fraction * fraction, 0.5 * right * right);
}

// 每个 PCF 样本与接收三角形的切平面比较，只保留浮点误差偏移。
// 正交深度写在 Cubemap 的 +X 面，PCF 按接收平面修正样本深度。
float directionalVisibility(vec3 point, vec3 normal)
{
    const float kDepthBias = 0.00004;
    vec3 ndc = (uDirectionalShadow * vec4(point, 1.0)).xyz;
    if (any(greaterThan(abs(ndc), vec3(1.0))))
    {
        return 1.0;
    }

    mat3 rows = transpose(mat3(uDirectionalShadow));
    vec3 projectedNormal;
    for (int axis = 0; axis < 3; ++axis)
    {
        projectedNormal[axis] = dot(rows[axis], normal) / dot(rows[axis], rows[axis]);
    }
    vec2 slope = abs(projectedNormal.z) > 0.00001
        ? -projectedNormal.xy / projectedNormal.z : vec2(0.0);
    float texel = uShadowTexel;
    vec2 center = floor((ndc.xy + 1.0) / texel) * texel + 0.5 * texel - 1.0;
    float visible = 0.0;
    const int kRadius = 1;
    for (int y = -kRadius; y <= kRadius; ++y)
    {
        for (int x = -kRadius; x <= kRadius; ++x)
        {
            vec2 uv = clamp(center + vec2(x, y) * texel, -1.0 + 0.5 * texel, 1.0 - 0.5 * texel);
            vec3 lookup = vec3(1.0, -uv.y, -uv.x);
            float depth = textureLod(uShadowMap, lookup, 0.0).r;
            float receiver = (ndc.z + dot(slope, uv - ndc.xy)) * 0.5 + 0.5;
            visible += receiver - kDepthBias <= depth ? 1.0 : 0.0;
        }
    }
    return visible / float((2 * kRadius + 1) * (2 * kRadius + 1));
}

float shadowVisibility(vec3 point, vec3 normal)
{
    vec3 receiverNormal = normalize(cross(dFdx(point), dFdy(point)));
    vec3 normalDx = dFdx(normal), normalDy = dFdy(normal);
    const float kFlatNormalEpsilon = 0.0000000001;
    // 平面法线无需差分，避免世界坐标差分误差在掠射角被放大。
    if (dot(normalDx, normalDx) + dot(normalDy, normalDy) < kFlatNormalEpsilon)
    {
        receiverNormal = normal;
    }
    if (!uShadowEnabled)
    {
        return 1.0;
    }
    if (uLightType == kDirectionalLight)
    {
        return directionalVisibility(point, receiverNormal);
    }
    vec3 delta = point - uLight;
    float distanceToLight = length(delta);
    if (distanceToLight <= uShadowNear || distanceToLight >= uShadowFar)
    {
        return 1.0;
    }
    float texelAngle = uShadowTexel;
    float resolution = 2.0 / texelAngle;
    vec3 faceAxis, uAxis, vAxis;
    shadowBasis(delta, faceAxis, uAxis, vAxis);
    vec2 uv = vec2(dot(delta, uAxis), dot(delta, vAxis)) / dot(delta, faceAxis);
    vec2 texel = (uv * 0.5 + 0.5) * resolution;
    vec2 cell = floor(texel);
    vec2 fraction = texel - cell - 0.5;
    vec3 weightsX = shadowWeights(fraction.x);
    vec3 weightsY = shadowWeights(fraction.y);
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
            vec2 sampleUv = (cell + vec2(x, y) + 0.5) * texelAngle - 1.0;
            vec3 sampleDirection = shadowTexelRay(faceAxis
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
            float depth = textureLod(uShadowMap, sampleDirection, 0.0).r * uShadowFar;
            float bias = max(kMinBias, receiverDepth * kRelativeBias);
            float weight = weightsX[x + kRadius] * weightsY[y + kRadius];
            visible += depth >= uShadowFar || receiverDepth - bias <= depth ? weight : 0.0;
            samples += weight;
        }
    }
    return samples > 0.0 ? visible / samples : 1.0;
}

vec3 pbrColor(vec3 baseColor, vec3 normal, vec3 eye, vec3 light, float visibility)
{
    const float pi = 3.14159265358979323846;
    const float metallic = clamp(uPbr.y, 0.0, 1.0);
    const float roughness = clamp(uPbr.z, 0.04, 1.0);
    const float normalDotView = max(dot(normal, eye), 0.0);
    const float normalDotLight = max(dot(normal, light), 0.0);
    if (normalDotLight <= 0.0)
    {
        return baseColor * uMaterial.x;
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
    return (diffuse + specular) * normalDotLight * visibility + baseColor * uMaterial.x;
}

void main()
{
    if (uSkyPass)
    {
        const vec3 environment = texture(uIblSky, rotateEnv(normalize(vWorldPosition))).rgb
            * uIblData.z * exp2(uIblData.w);
        outColor = vec4(pow(environment / (vec3(1.0) + environment), vec3(1.0 / 2.2)), 1.0);
        return;
    }

    if (uClipEnabled && dot(uClipPlane, vec4(vWorldPosition, 1.0)) < -0.001)
    {
        discard;
    }

    if (uGrid)
    {
        outColor = gridColor();
        return;
    }

    vec3 eye = normalize(uEye - vWorldPosition);
    vec3 normal = normalize(vNormal);
    normal = faceforward(normal, -eye, normal);
    vec3 light = uLightType == kDirectionalLight
        ? -uLightDirection.xyz : normalize(uLight - vWorldPosition);
    float cone = uLightType == kSpotLight
        ? smoothstep(uLightDirection.w, uInnerCone, dot(uLightDirection.xyz, -light)) : 1.0;
    float diffuse = max(dot(normal, light), 0.0);
    float specular = max(dot(reflect(-light, normal), eye), 0.0);
    vec3 baseColor = uPatternType == 0 ? uColor : patternColor();
    float visibility = shadowVisibility(vWorldPosition, normal) * cone;
    vec3 color = uPbr.x > 0.5
        ? pbrColor(baseColor, normal, eye, light, visibility)
        : baseColor * (uMaterial.x + uMaterial.y * diffuse * visibility);
    if (uIblData.x > 0.5)
    {
        color += environmentColor(baseColor, normal, eye);
    }
    if (uPbr.x <= 0.5 && diffuse > 0.0)
    {
        color += vec3(uMaterial.z * pow(specular, max(uMaterial.w, 0.001))) * visibility;
    }

    // 反射纹理已包含场景光照，仅对局部光照乘灯光强度。
    color *= uIntensity;

    if (uReflectionEnabled)
    {
        vec4 reflectionPosition = uReflectionViewProjection * vec4(vWorldPosition, 1.0);
        if (reflectionPosition.w > 0.0)
        {
            vec2 reflectionUv = reflectionPosition.xy / reflectionPosition.w * 0.5 + 0.5;
            if (all(greaterThanEqual(reflectionUv, vec2(0.0)))
                && all(lessThanEqual(reflectionUv, vec2(1.0))))
            {
                color = mix(color, texture(uReflectionTexture, reflectionUv).rgb,
                    clamp(uReflective, 0.0, 1.0));
            }
        }
    }

    if (uCubeReflectionEnabled)
    {
        vec3 reflectionDirection = reflect(-eye, normal);
        color = mix(color, texture(uCubeReflectionTexture, reflectionDirection).rgb,
            clamp(uReflective, 0.0, 1.0));
    }

    if (!uReflectionPass)
    {
        color = uIblData.x > 0.5 ? pow(color / (vec3(1.0) + color), vec3(1.0 / 2.2))
            : pow(clamp(color, 0.0, 1.0), vec3(1.0 / 2.2));
    }
    if (uSelected)
    {
        float rim = 1.0 - smoothstep(0.0, 0.32, dot(eye, normal));
        color = mix(color, vec3(1.0, 0.69, 0.15), 0.27 + rim * 0.73);
    }
    outColor = vec4(color, 1.0);
}
