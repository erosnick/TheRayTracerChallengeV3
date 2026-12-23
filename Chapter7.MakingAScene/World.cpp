#include "World.h"
#include "../Chapter4.Transformations/Transformations.h"

#include <algorithm>
#include <cmath>

namespace raytracer
{
namespace
{
constexpr Color black(0, 0, 0);
constexpr int maxRemaining = 5;
}

Intersections World::intersect(const Ray& ray) const
{
    Intersections result;

    for (const auto& object : objects_)
    {
        Intersections intersections = object->intersect(ray);
        result.insert(result.end(), intersections.begin(), intersections.end());
    }

    std::sort(result.begin(), result.end(), [](const Intersection& a, const Intersection& b)
    {
        return a.t() < b.t();
    });

    return result;
}

bool World::isShadowed(const Tuple& point) const
{
    if (!light_)
    {
        return false;
    }

    const Tuple toLight = light_->position() - point;
    const double distance = magnitude(toLight);
    const Ray ray(point, toLight / distance);
    const auto shadowHit = hit(intersect(ray));

    return shadowHit && shadowHit->t() < distance;
}

Color World::shadeHit(const HitComputations& computations, int remaining) const
{
    if (!light_)
    {
        return black;
    }

    const bool shadowed = isShadowed(computations.overPoint());
    const Color surface = lighting(computations.object().material(), *light_,
                                   computations.overPoint(), computations.eye(),
                                   computations.normal(), shadowed);
    const Color reflected = reflectedColor(computations, remaining);
    const Color refracted = refractedColor(computations, remaining);
    const Material& material = computations.object().material();

    if (material.reflective() > 0.0 && material.transparency() > 0.0)
    {
        const double reflectance = computations.schlick();
        return surface + reflected * reflectance + refracted * (1.0 - reflectance);
    }

    return surface + reflected + refracted;
}

Color World::colorAt(const Ray& ray, int remaining) const
{
    const Intersections intersections = intersect(ray);
    const auto selected = hit(intersections);

    if (!selected)
    {
        return black;
    }

    for (std::size_t index = 0; index < intersections.size(); ++index)
    {
        if (intersections[index].t() == selected->t()
            && &intersections[index].object() == &selected->object())
        {
            const HitComputations computations(intersections, index, ray);
            return shadeHit(computations, remaining);
        }
    }

    return black;
}

Color World::reflectedColor(const HitComputations& computations, int remaining) const
{
    const double reflectivity = computations.object().material().reflective();

    if (remaining <= 0 || reflectivity == 0.0)
    {
        return black;
    }

    const Ray ray(computations.overPoint(), computations.reflection());
    return colorAt(ray, remaining - 1) * reflectivity;
}

Color World::refractedColor(const HitComputations& computations, int remaining) const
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
    const Ray ray(computations.underPoint(), direction);

    return colorAt(ray, remaining - 1) * material.transparency();
}

World defaultWorld()
{
    World world;
    world.setLight(pointLight(point(-10, 10, -10), Color(1, 1, 1)));

    Sphere first;
    Material firstMaterial;
    firstMaterial.setColor(Color(0.8, 1.0, 0.6));
    firstMaterial.setDiffuse(0.7);
    firstMaterial.setSpecular(0.2);
    first.setMaterial(firstMaterial);
    world.addObject(std::move(first));

    Sphere second;
    second.setTransform(scaling(0.5, 0.5, 0.5));
    world.addObject(std::move(second));

    return world;
}
}
