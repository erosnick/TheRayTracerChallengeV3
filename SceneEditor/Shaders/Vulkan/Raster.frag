#version 450
#extension GL_GOOGLE_include_directive : require

#include "RasterData.glsl"
layout(set = 0, binding = 1) uniform samplerCube shadowMap;
layout(set = 0, binding = 2) uniform sampler2D planeReflection;
layout(set = 0, binding = 3) uniform samplerCube sphereReflection;
layout(set = 0, binding = 4) uniform samplerCube iblSky;
layout(set = 0, binding = 5) uniform samplerCube iblDiffuse;
layout(set = 0, binding = 6) uniform samplerCube iblSpecular;
layout(set = 0, binding = 7) uniform sampler2D iblBrdf;

const float kShadowPass = 1.0;
const float kDirectionalLight = 1.0;
const float kSpotLight = 2.0;
const float kCapturePass = 2.0;
const float kClipEpsilon = 0.001;
const float kGamma = 2.2;


layout(location = 0) in vec3 vWorldPosition;
layout(location = 1) in vec3 vWorldNormal;
layout(location = 0) out vec4 outColor;

const float kGridMarker = -1.0;

vec3 rotateEnvironment(vec3 direction)
{
    float c = cos(drawData.iblRotation.x);
    float s = sin(drawData.iblRotation.x);
    return vec3(c * direction.x - s * direction.z, direction.y,
        s * direction.x + c * direction.z);
}

#include "Perlin.glsl"

vec3 patternColor()
{
    vec3 objectPoint = (drawData.inverseModel * vec4(vWorldPosition, 1.0)).xyz;
    if (drawData.gradient.w > 0.5)
    {
        objectPoint.y = 0.0;
    }
    vec3 point = (drawData.inversePattern * vec4(objectPoint, 1.0)).xyz;
    if (drawData.gradient.w > 0.5)
    {
        point.y = 0.0;
    }
    point = perlinPoint(point);
    int patternType = int(drawData.gradient.z + 0.5);
    if (patternType == 1)
    {
        return mod(floor(point.x), 2.0) == 0.0 ? drawData.patternA.rgb : drawData.patternB.rgb;
    }
    if (patternType == 2)
    {
        vec4 gradientPoint = drawData.gradientTransform
            * vec4(objectPoint + vec3(drawData.gradient.x, 0.0, 0.0), 1.0);
        gradientPoint.xyz = perlinPoint(gradientPoint.xyz);
        return mix(drawData.patternA.rgb, drawData.patternB.rgb,
            fract(gradientPoint.x * drawData.gradient.y));
    }
    if (patternType == 3)
    {
        float radius = length(point.xz);
        return mod(floor(radius), 2.0) == 0.0 ? drawData.patternA.rgb : drawData.patternB.rgb;
    }
    float cell = floor(point.x) + floor(point.y) + floor(point.z);
    return mod(cell, 2.0) == 0.0 ? drawData.patternA.rgb : drawData.patternB.rgb;
}

vec3 fresnelSchlick(float viewDotHalf, vec3 f0)
{
    return f0 + (vec3(1.0) - f0) * pow(1.0 - viewDotHalf, 5.0);
}

vec3 pbrColor(vec3 baseColor, vec3 normal, vec3 eye, vec3 light, float visibility)
{
    const float pi = 3.14159265358979323846;
    float metallic = clamp(drawData.pbr.y, 0.0, 1.0);
    float roughness = clamp(drawData.pbr.z, 0.04, 1.0);
    float normalDotView = max(dot(normal, eye), 0.0);
    float normalDotLight = max(dot(normal, light), 0.0);
    if (normalDotLight <= 0.0)
    {
        return baseColor * drawData.material.x;
    }
    vec3 halfVector = normalize(eye + light);
    float normalDotHalf = max(dot(normal, halfVector), 0.0);
    float viewDotHalf = max(dot(eye, halfVector), 0.0);
    vec3 f0 = mix(vec3(0.04), baseColor, metallic);
    vec3 fresnel = fresnelSchlick(viewDotHalf, f0);
    vec3 diffuse = (vec3(1.0) - fresnel) * (1.0 - metallic) * baseColor / pi;
    float alpha = roughness * roughness;
    float alphaSquared = alpha * alpha;
    float denominator = normalDotHalf * normalDotHalf * (alphaSquared - 1.0) + 1.0;
    float distribution = alphaSquared / (pi * denominator * denominator);
    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    float viewGeometry = normalDotView / (normalDotView * (1.0 - k) + k);
    float lightGeometry = normalDotLight / (normalDotLight * (1.0 - k) + k);
    vec3 specular = fresnel * distribution * viewGeometry * lightGeometry
        / max(4.0 * normalDotView * normalDotLight, 0.000001);
    return (diffuse + specular) * normalDotLight * visibility + baseColor * drawData.material.x;
}

vec3 environmentColor(vec3 baseColor, vec3 normal, vec3 eye, float metallic, float roughness)
{
    const float scale = drawData.iblData.z * exp2(drawData.iblData.w);
    const vec3 f0 = mix(vec3(0.04), baseColor, metallic);
    const float nv = max(dot(normal, eye), 0.0);
    const vec2 brdf = texture(iblBrdf, vec2(nv, roughness)).rg;
    const vec3 diffuse = texture(iblDiffuse, rotateEnvironment(normal)).rgb
        * baseColor * (1.0 - metallic);
    const vec3 reflection = rotateEnvironment(reflect(-eye, normal));
    const vec3 specular = textureLod(iblSpecular, reflection, roughness * 8.0).rgb
        * (f0 * brdf.x + brdf.y);
    return (diffuse + specular) * scale;
}

vec4 gridColor()
{
    vec2 point = vWorldPosition.xz;
    vec2 pixel = max(fwidth(point), vec2(0.0001));
    vec2 edge = abs(fract(point + 0.5) - 0.5) / pixel;
    float line = 1.0 - smoothstep(0.0, 1.0, min(edge.x, edge.y));
    float axisX = 1.0 - smoothstep(0.0, 1.4, abs(point.x) / pixel.x);
    float axisZ = 1.0 - smoothstep(0.0, 1.4, abs(point.y) / pixel.y);
    float axis = max(axisX, axisZ);
    line *= 1.0 - axis;
    vec3 grid = vec3(0.24, 0.29, 0.35) * line;
    grid = mix(grid, vec3(0.65, 0.26, 0.24), axisZ);
    grid = mix(grid, vec3(0.23, 0.43, 0.78), axisX);
    float fade = 1.0 - smoothstep(4.0, 28.0, distance(drawData.eye.xyz, vWorldPosition));
    return vec4(grid, max(line * 0.58, axis) * fade);
}

// 阴影六面图存储径向距离的 IEEE float 位，RGBA8 仅作为无损容器。
vec4 packDistance(float distance)
{
    uint bits = floatBitsToUint(distance);
    return vec4(uvec4(bits, bits >> 8, bits >> 16, bits >> 24) & uvec4(255)) / 255.0;
}

float unpackDistance(vec4 encoded)
{
    uvec4 bytes = uvec4(round(encoded * 255.0));
    return uintBitsToFloat(bytes.x | (bytes.y << 8) | (bytes.z << 16) | (bytes.w << 24));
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
    vec3 ndc = (drawData.directionalShadow * vec4(point, 1.0)).xyz;
    if (any(greaterThan(abs(ndc), vec3(1.0))))
    {
        return 1.0;
    }

    mat3 rows = transpose(mat3(drawData.directionalShadow));
    vec3 projectedNormal;
    for (int axis = 0; axis < 3; ++axis)
    {
        projectedNormal[axis] = dot(rows[axis], normal) / dot(rows[axis], rows[axis]);
    }
    vec2 slope = abs(projectedNormal.z) > 0.00001
        ? -projectedNormal.xy / projectedNormal.z : vec2(0.0);
    float texel = drawData.shadow.z;
    vec2 center = floor((ndc.xy + 1.0) / texel) * texel + 0.5 * texel - 1.0;
    float visible = 0.0;
    const int kRadius = 1;
    for (int y = -kRadius; y <= kRadius; ++y)
    {
        for (int x = -kRadius; x <= kRadius; ++x)
        {
            vec2 uv = clamp(center + vec2(x, y) * texel, -1.0 + 0.5 * texel, 1.0 - 0.5 * texel);
            vec3 lookup = vec3(1.0, -uv.y, -uv.x);
            float depth = unpackDistance(textureLod(shadowMap, lookup, 0.0));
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
    if (!(drawData.shadow.w > 0.5))
    {
        return 1.0;
    }
    if (drawData.lightPosition.w == kDirectionalLight)
    {
        return directionalVisibility(point, receiverNormal);
    }
    vec3 delta = point - drawData.lightPosition.xyz;
    float distanceToLight = length(delta);
    if (distanceToLight <= drawData.shadow.x || distanceToLight >= drawData.shadow.y)
    {
        return 1.0;
    }
    float texelAngle = drawData.shadow.z;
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
            float depth = unpackDistance(textureLod(shadowMap, sampleDirection, 0.0));
            float bias = max(kMinBias, receiverDepth * kRelativeBias);
            float weight = weightsX[x + kRadius] * weightsY[y + kRadius];
            visible += depth >= drawData.shadow.y || receiverDepth - bias <= depth ? weight : 0.0;
            samples += weight;
        }
    }
    return samples > 0.0 ? visible / samples : 1.0;
}

void main()
{
    if (drawData.flags.y > 0.5)
    {
        vec3 color = texture(iblSky, rotateEnvironment(normalize(vWorldPosition))).rgb
            * drawData.iblData.z * exp2(drawData.iblData.w);
        color = pow(color / (vec3(1.0) + color), vec3(1.0 / kGamma));
        outColor = vec4(color, 1.0);
        return;
    }
    if (drawData.flags.w > 0.5 && dot(drawData.clipPlane, vec4(vWorldPosition, 1.0)) < -kClipEpsilon)
    {
        discard;
    }
    if (drawData.flags.z == kShadowPass)
    {
        if (drawData.lightPosition.w == kDirectionalLight)
        {
            outColor = packDistance(gl_FragCoord.z);
            return;
        }
        float distance = length(vWorldPosition - drawData.lightPosition.xyz);
        if (distance <= drawData.shadow.x || distance >= drawData.shadow.y) { discard; }
        outColor = packDistance(distance);
        return;
    }
    if (drawData.material.x == kGridMarker)
    {
        outColor = gridColor();
        return;
    }
    vec3 eye = normalize(drawData.eye.xyz - vWorldPosition);
    vec3 normal = normalize(vWorldNormal);
    normal = faceforward(normal, -eye, normal);
    vec3 light = drawData.lightPosition.w == kDirectionalLight
        ? -drawData.lightDirection.xyz : normalize(drawData.lightPosition.xyz - vWorldPosition);
    float cone = drawData.lightPosition.w == kSpotLight
        ? smoothstep(drawData.lightDirection.w, drawData.intensity.w,
            dot(drawData.lightDirection.xyz, -light)) : 1.0;
    float diffuse = max(dot(normal, light), 0.0);
    float specular = max(dot(reflect(-light, normal), eye), 0.0);
    vec3 baseColor = drawData.gradient.z < 0.5 ? drawData.color.rgb : patternColor();
    float visibility = shadowVisibility(vWorldPosition, normal) * cone;
    vec3 color = drawData.pbr.x > 0.5
        ? pbrColor(baseColor, normal, eye, light, visibility)
        : baseColor * (drawData.material.x + drawData.material.y * diffuse * visibility);
    if (drawData.iblData.x > 0.5)
    {
        float metallic = drawData.pbr.x > 0.5 ? drawData.pbr.y : 0.0;
        float roughness = drawData.pbr.x > 0.5 ? drawData.pbr.z : 0.5;
        color += environmentColor(baseColor, normal, eye, metallic, roughness);
    }
    if (drawData.pbr.x <= 0.5 && diffuse > 0.0)
    {
        color += vec3(drawData.material.z * pow(specular, max(drawData.material.w, 0.001))) * visibility;
    }
    color *= drawData.intensity.rgb;
    float reflective = clamp(drawData.optical.x, 0.0, 1.0);
    if (drawData.optical.y > 0.5)
    {
        vec4 point = drawData.reflectionProjection * vec4(vWorldPosition, 1.0);
        vec2 uv = point.xy / point.w * 0.5 + 0.5;
        if (point.w > 0.0 && all(greaterThanEqual(uv, vec2(0))) && all(lessThanEqual(uv, vec2(1))))
        {
            color = mix(color, texture(planeReflection, uv).rgb, reflective);
        }
    }
    if (drawData.optical.z > 0.5)
    {
        color = mix(color, texture(sphereReflection, reflect(-eye, normal)).rgb, reflective);
    }
    // 捕获通道保留线性颜色，主视图在合成反射之后只做一次 gamma。
    if (drawData.flags.z != kCapturePass)
    {
        color = drawData.iblData.x > 0.5
            ? pow(color / (vec3(1.0) + color), vec3(1.0 / kGamma))
            : pow(clamp(color, 0.0, 1.0), vec3(1.0 / kGamma));
    }
    if (drawData.flags.x > 0.5)
    {
        float rim = 1.0 - smoothstep(0.0, 0.32, dot(eye, normal));
        color = mix(color, vec3(1.0, 0.69, 0.15), 0.27 + rim * 0.73);
    }
    outColor = vec4(color, 1.0);
}
