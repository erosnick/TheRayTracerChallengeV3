#version 450
#extension GL_GOOGLE_include_directive : require

#include "RasterData.glsl"
layout(set = 0, binding = 1) uniform samplerCube shadowMap;
layout(set = 0, binding = 2) uniform sampler2D planeReflection;
layout(set = 0, binding = 3) uniform samplerCube sphereReflection;

const float kShadowPass = 1.0;
const float kCapturePass = 2.0;
const float kClipEpsilon = 0.001;
const float kGamma = 2.2;


layout(location = 0) in vec3 vWorldPosition;
layout(location = 1) in vec3 vWorldNormal;
layout(location = 0) out vec4 outColor;

const float kGridMarker = -1.0;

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

vec3 gridColor()
{
    vec2 point = vWorldPosition.xz;
    vec2 pixel = max(fwidth(point), vec2(0.0001));
    vec2 edge = abs(fract(point + 0.5) - 0.5) / pixel;
    float line = 1.0 - smoothstep(0.0, 1.0, min(edge.x, edge.y));
    float axis = max(1.0 - smoothstep(0.0, 1.4, abs(point.x) / pixel.x),
        1.0 - smoothstep(0.0, 1.4, abs(point.y) / pixel.y));
    line *= 1.0 - axis;
    vec3 grid = vec3(0.24, 0.29, 0.35) * line;
    float fade = 1.0 - smoothstep(4.0, 28.0, distance(drawData.eye.xyz, vWorldPosition));
    return mix(drawData.color.rgb, grid, line * fade * 0.58);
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

float shadowVisibility(vec3 normal)
{
    if (drawData.shadow.w < 0.5) { return 1.0; }
    vec3 delta = vWorldPosition - drawData.lightPosition.xyz;
    float distance = length(delta);
    if (distance <= drawData.shadow.x || distance >= drawData.shadow.y) { return 1.0; }
    vec3 direction = delta / distance;
    vec3 axis = abs(direction.y) < 0.99 ? vec3(0, 1, 0) : vec3(1, 0, 0);
    vec3 tangent = normalize(cross(direction, axis));
    vec3 bitangent = cross(direction, tangent);
    float cosine = max(dot(normal, -direction), 0.1);
    float slope = sqrt(max(0.0, 1.0 - cosine * cosine)) / cosine;
    // 与已有光栅路径相同的斜率偏移及 3×3 角空间 PCF，支持跨 Cubemap 面采样。
    float bias = distance * drawData.shadow.z * max(0.5, 2.0 * slope);
    float visible = 0.0;
    const int radius = 1;
    for (int y = -radius; y <= radius; ++y)
    {
        for (int x = -radius; x <= radius; ++x)
        {
            vec3 sampleDirection = direction + (tangent * float(x) + bitangent * float(y)) * drawData.shadow.z;
            float depth = unpackDistance(texture(shadowMap, sampleDirection));
            visible += distance - bias <= depth ? 1.0 : 0.0;
        }
    }
    return visible / float((2 * radius + 1) * (2 * radius + 1));
}

void main()
{
    if (drawData.flags.w > 0.5 && dot(drawData.clipPlane, vec4(vWorldPosition, 1.0)) < -kClipEpsilon)
    {
        discard;
    }
    if (drawData.flags.z == kShadowPass)
    {
        float distance = length(vWorldPosition - drawData.lightPosition.xyz);
        if (distance <= drawData.shadow.x || distance >= drawData.shadow.y) { discard; }
        outColor = packDistance(distance);
        return;
    }
    if (drawData.material.x == kGridMarker)
    {
        outColor = vec4(gridColor(), 1.0);
        return;
    }
    vec3 eye = normalize(drawData.eye.xyz - vWorldPosition);
    vec3 normal = normalize(vWorldNormal);
    normal = faceforward(normal, -eye, normal);
    vec3 light = normalize(drawData.lightPosition.xyz - vWorldPosition);
    float diffuse = max(dot(normal, light), 0.0);
    float specular = max(dot(reflect(-light, normal), eye), 0.0);
    vec3 baseColor = drawData.gradient.z < 0.5 ? drawData.color.rgb : patternColor();
    float visibility = shadowVisibility(normal);
    vec3 color = drawData.pbr.x > 0.5
        ? pbrColor(baseColor, normal, eye, light, visibility)
        : baseColor * (drawData.material.x + drawData.material.y * diffuse * visibility);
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
        color = pow(clamp(color, 0.0, 1.0), vec3(1.0 / kGamma));
    }
    if (drawData.flags.x > 0.5)
    {
        float rim = 1.0 - smoothstep(0.0, 0.32, dot(eye, normal));
        color = mix(color, vec3(1.0, 0.69, 0.15), 0.27 + rim * 0.73);
    }
    outColor = vec4(color, 1.0);
}
