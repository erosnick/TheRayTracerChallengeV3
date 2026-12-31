vec3 patternAt(ObjectData object, vec3 worldPosition)
{
    vec3 objectPosition = (object.inverseModel * vec4(worldPosition, 1.0)).xyz;
    if (object.type.x == kPlane)
    {
        // 消除平面求交误差，防止 floor(y) 在零点两侧翻转棋盘格。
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
    vec3 result = baseColor * sceneData.lightIntensity.xyz * object.material.x;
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
    return result + (diffuse + specular) * sceneData.lightIntensity.xyz
        * normalDotLight * visibility;
}

vec3 shade(Hit hit, vec3 rayDirection)
{
    ObjectData object = objects[hit.objectIndex];
    vec3 baseColor = object.type.y == 0 ? object.color.rgb : patternAt(object, hit.position);
    vec3 effectiveColor = baseColor * sceneData.lightIntensity.xyz;
    vec3 color = effectiveColor * object.material.x;
    // 平行光向光源反向发射，点光与聚光的阴影止于灯位置。
    bool directional = sceneData.lightPosition.w == kDirectionalLight;
    vec3 toLight = sceneData.lightPosition.xyz - hit.position;
    float lightDistance = directional ? kRayLimit : length(toLight);
    if (lightDistance > kRayEpsilon)
    {
        vec3 lightDirection = directional ? -sceneData.lightDirection.xyz : toLight / lightDistance;
        float cone = sceneData.lightPosition.w == kSpotLight
            ? smoothstep(sceneData.lightDirection.w, sceneData.lightIntensity.w, dot(-lightDirection, sceneData.lightDirection.xyz))
            : 1.0;
        float diffuseFactor = dot(hit.normal, lightDirection);
        if (diffuseFactor > 0.0 && cone > 0.0)
        {
            float visibility = cone * lightVisibility(hit.position, hit.normal, lightDirection, lightDistance);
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
                color += sceneData.lightIntensity.xyz * object.material.z * specularFactor * visibility;
            }
        }
    }

    if (sceneData.iblData.x > 0.5)
    {
        const float metallic = object.pbr.x > 0.5 ? clamp(object.pbr.y, 0.0, 1.0) : 0.0;
        const float roughness = clamp(object.pbr.x > 0.5 ? object.pbr.z : 0.5, 0.04, 1.0);
        const vec3 eye = -rayDirection;
        const vec3 f0 = mix(vec3(0.04), baseColor, metallic);
        const float nv = max(dot(hit.normal, eye), 0.0);
        const vec3 reflection = reflect(-eye, hit.normal);
        const vec2 brdf = texture(iblBrdf,
            vec2(nv, roughness)).rg;
        const vec3 diffuse = texture(iblDiffuse, hit.normal).rgb
            * baseColor * (1.0 - metallic);
        const vec3 specular = textureLod(iblSpecular, reflection, roughness * 8.0).rgb
            * (f0 * brdf.x + brdf.y);
        color += (diffuse + specular) * sceneData.iblData.z * exp2(sceneData.iblData.w);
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
