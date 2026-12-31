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

bool intersectObject(int i, vec3 origin, vec3 direction, float maxDistance, out Hit closest)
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

    if (distance <= kRayEpsilon || distance >= maxDistance)
    {
        return false;
    }
    closest.distance = distance;
    closest.position = origin + direction * distance;
    closest.normal = normalize(mat3(object.normalModel) * localNormal);
    if (dot(closest.normal, direction) > 0.0)
    {
        closest.normal = -closest.normal;
    }
    closest.objectIndex = i;
    return true;
}
