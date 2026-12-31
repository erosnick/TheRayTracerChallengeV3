#include "ShadowWorld.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace raytracer
{
namespace
{
constexpr Color black(0, 0, 0);
constexpr Color cornflowerBlue(100.0 / 255.0, 149.0 / 255.0, 237.0 / 255.0);

Color toneMap(const Color& color)
{
    return {color.red() / (1.0 + color.red()), color.green() / (1.0 + color.green()),
        color.blue() / (1.0 + color.blue())};
}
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
    Color surface = black;
    if (light())
    {
        surface = lightingWithVisibility(computations.object().material(), *light(),
            computations.point(), computations.eye(), computations.normal(),
            lightVisibility(computations.overPoint()), &computations.object());
    }
    if (environment_ && environmentSettings_.Enabled())
    {
        const Material& material = computations.object().material();
        const auto rotate = [&](const Tuple& direction)
        {
            const double angle = environmentSettings_.Rotation();
            const double cosine = std::cos(angle);
            const double sine = std::sin(angle);
            return vector(cosine * direction.x() - sine * direction.z(), direction.y(),
                sine * direction.x() + cosine * direction.z());
        };
        const Tuple normal = computations.normal();
        const Tuple eye = computations.eye();
        const Tuple reflectedDirection = rotate(reflect(-eye, normal));
        const float roughness = static_cast<float>(material.pbrEnabled()
            ? std::clamp(material.roughness(), 0.04, 1.0) : 0.5);
        const float metallic = static_cast<float>(material.pbrEnabled()
            ? std::clamp(material.metallic(), 0.0, 1.0) : 0.0);
        const Color base = material.colorAt(computations.object(), computations.point());
        const glm::vec3 f0 = glm::mix(glm::vec3(0.04f),
            glm::vec3(static_cast<float>(base.red()), static_cast<float>(base.green()),
                static_cast<float>(base.blue())), metallic);
        const float nDotV = static_cast<float>(std::clamp(dot(normal, eye), 0.0, 1.0));
        // 与 GPU 路径共用漫反射、粗糙镜面和 BRDF 积分贴图。
        const auto brdf = environment_->SampleBrdf(nDotV, roughness);
        const auto diffuse = environment_->Sample(1,
            glm::vec3(rotate(normal).x(), rotate(normal).y(), rotate(normal).z()))
            * (1.0f - metallic);
        const auto specular = environment_->Sample(2,
            glm::vec3(reflectedDirection.x(), reflectedDirection.y(), reflectedDirection.z()),
            roughness * 8.0f) * (f0 * brdf.x + brdf.y);
        const float intensity = environmentSettings_.Intensity()
            * std::exp2(environmentSettings_.Exposure());
        const Color ibl((diffuse.x * base.red() + specular.x) * intensity,
            (diffuse.y * base.green() + specular.y) * intensity,
            (diffuse.z * base.blue() + specular.z) * intensity);
        surface = surface + ibl;
    }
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
        if (environment_ && environmentSettings_.Enabled() && environmentSettings_.Background())
        {
            const double angle = environmentSettings_.Rotation();
            const double cosine = std::cos(angle);
            const double sine = std::sin(angle);
            const auto direction = vector(cosine * ray.direction().x() - sine * ray.direction().z(),
                ray.direction().y(), sine * ray.direction().x() + cosine * ray.direction().z());
            const auto sampled = environment_->Sample(0,
                glm::vec3(direction.x(), direction.y(), direction.z()));
            const float scale = environmentSettings_.Intensity()
                * std::exp2(environmentSettings_.Exposure());
            // 环境贴图保持线性 HDR，先压缩亮度再交给 PPM 伽马校正。
            return toneMap(Color(sampled.x * scale, sampled.y * scale, sampled.z * scale));
        }
        return cornflowerBlue;
    }

    for (std::size_t index = 0; index < intersections.size(); ++index)
    {
        if (intersections[index].t() == selected->t()
            && &intersections[index].object() == &selected->object())
        {
            const Color color = shadeHit(HitComputations(intersections, index, ray), remaining);
            return environment_ && environmentSettings_.Enabled() ? toneMap(color) : color;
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
