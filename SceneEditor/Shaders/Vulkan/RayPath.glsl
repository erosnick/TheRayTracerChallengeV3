void main()
{
#ifdef HARDWARE_RT
    ivec2 pixel = ivec2(gl_LaunchIDEXT.xy);
#else
    ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
#endif
    if (any(greaterThanEqual(pixel, sceneData.resolutionData.xy)))
    {
        return;
    }

    vec2 screen = (vec2(pixel) + 0.5) / vec2(sceneData.resolutionData.xy) * 2.0 - 1.0;
    screen.y = -screen.y;
    vec3 direction = normalize(sceneData.forward.xyz
        + sceneData.right.xyz * screen.x * sceneData.cameraScale.x
        + sceneData.up.xyz * screen.y * sceneData.cameraScale.y);
    const int kMaxDepth = 5;
    const int kMaxPaths = 64;
    Path paths[kMaxPaths];
    int pathCount = 1;
    paths[0] = Path(sceneData.cameraPosition.xyz, direction, vec3(1.0), 1.0, 0);
    vec3 color = vec3(0.0);

    while (pathCount > 0)
    {
        Path path = paths[--pathCount];
        Hit hit;
        if (!findHit(path.origin, path.direction, 1e30, hit))
        {
            vec3 background = sceneData.backgroundColor.xyz;
            if (sceneData.iblData.x > 0.5 && sceneData.iblData.y > 0.5)
            {
                float c = cos(sceneData.iblRotation.x);
                float s = sin(sceneData.iblRotation.x);
                vec3 rotated = vec3(c * path.direction.x - s * path.direction.z,
                    path.direction.y, s * path.direction.x + c * path.direction.z);
                background = texture(iblSky, rotated).rgb * sceneData.iblData.z
                    * exp2(sceneData.iblData.w);
            }
            color += path.throughput * background;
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
    color = sceneData.iblData.x > 0.5
        ? pow(color / (vec3(1.0) + color), vec3(1.0 / kGamma))
        : pow(clamp(color, 0.0, 1.0), vec3(1.0 / kGamma));
    imageStore(uOutput, pixel, vec4(color, 1.0));
}
