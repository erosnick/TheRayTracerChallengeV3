#include "ShadowWorld.h"

#include <algorithm>
#include <cmath>

namespace raytracer
{
namespace
{
constexpr Color black(0, 0, 0);
constexpr Color cornflowerBlue(100.0 / 255.0, 149.0 / 255.0, 237.0 / 255.0);
}

ShadowWorld::ShadowWorld(const World& world)
    : World(world)
{
}

double ShadowWorld::lightVisibility(const Tuple& point) const
{
    if (!light())
    {
        return 1.0;
    }

    const Tuple toLight = light()->position() - point;
    const double distance = magnitude(toLight);
    if (distance <= 0.0)
    {
        return 1.0;
    }

    const Ray ray(point, toLight / distance);
    double visibility = 1.0;
    const auto intersections = intersect(ray);
    for (const auto& intersection : intersections)
    {
        if (intersection.t() <= 0.0)
        {
            continue;
        }
        if (intersection.t() >= distance)
        {
            break;
        }

        visibility *= std::clamp(intersection.object().material().transparency(), 0.0, 1.0);
        if (visibility <= 0.0)
        {
            return 0.0;
        }
    }

    return visibility;
}

bool ShadowWorld::isShadowed(const Tuple& point) const
{
    return lightVisibility(point) < 1.0;
}

Color ShadowWorld::shadeHit(const HitComputations& computations, int remaining) const
{
    if (!light())
    {
        return black;
    }

    const Color surface = lightingWithVisibility(computations.object().material(), *light(),
                                                computations.point(), computations.eye(),
                                                computations.normal(),
                                                lightVisibility(computations.overPoint()),
                                                &computations.object());
    const Color reflected = reflectedColor(computations, remaining);
    const Color refracted = refractedColor(computations, remaining);
    const Material& material = computations.object().material();

    const bool useFresnel = material.reflective() > 0.0 && material.transparency() > 0.0;
    const double reflectionFactor = useFresnel ? computations.schlick() : 1.0;
    const double refractionFactor = useFresnel ? 1.0 - reflectionFactor : 1.0;

    // PBR 仅用剩余权重着色表面，避免把漫反射叠加到全透明玻璃上。
    const double surfaceWeight = material.pbrEnabled()
        ? std::max(0.0, 1.0 - material.reflective() * reflectionFactor
            - material.transparency() * refractionFactor)
        : 1.0;
    return surface * surfaceWeight + reflected * reflectionFactor + refracted * refractionFactor;
}

Color ShadowWorld::colorAt(const Ray& ray, int remaining) const
{
    const Intersections intersections = intersect(ray);
    const auto selected = hit(intersections);

    if (!selected)
    {
        return cornflowerBlue;
    }

    for (std::size_t index = 0; index < intersections.size(); ++index)
    {
        if (intersections[index].t() == selected->t()
            && &intersections[index].object() == &selected->object())
        {
            return shadeHit(HitComputations(intersections, index, ray), remaining);
        }
    }

    return cornflowerBlue;
}

Color ShadowWorld::reflectedColor(const HitComputations& computations, int remaining) const
{
    const double reflectivity = computations.object().material().reflective();
    if (remaining <= 0 || reflectivity == 0.0)
    {
        return black;
    }

    return colorAt(Ray(computations.overPoint(), computations.reflection()), remaining - 1)
        * reflectivity;
}

Color ShadowWorld::refractedColor(const HitComputations& computations, int remaining) const
{
    const Material& material = computations.object().material();
    if (remaining <= 0 || material.transparency() == 0.0)
    {
        return black;
    }

    const double ratio = computations.n1() / computations.n2();
    const double cosineI = dot(computations.eye(), computations.normal());
    const double sineSquaredT = ratio * ratio * (1.0 - cosineI * cosineI);
    if (sineSquaredT > 1.0)
    {
        return black;
    }

    const double cosineT = std::sqrt(1.0 - sineSquaredT);
    const Tuple direction = computations.normal() * (ratio * cosineI - cosineT)
        - computations.eye() * ratio;
    return colorAt(Ray(computations.underPoint(), direction), remaining - 1)
        * material.transparency();
}
}
