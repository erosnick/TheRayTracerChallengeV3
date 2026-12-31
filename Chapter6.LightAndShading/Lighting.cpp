#include "Lighting.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace raytracer
{
namespace
{
constexpr double kPi = 3.14159265358979323846;

double ggxDistribution(double normalDotHalf, double roughness)
{
    const double alpha = roughness * roughness;
    const double alphaSquared = alpha * alpha;
    const double denominator = normalDotHalf * normalDotHalf
        * (alphaSquared - 1.0) + 1.0;
    return alphaSquared / (kPi * denominator * denominator);
}

double smithGeometry(double normalDotView, double normalDotLight, double roughness)
{
    const double k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    const auto geometry = [k](double normalDotDirection)
    {
        return normalDotDirection / (normalDotDirection * (1.0 - k) + k);
    };
    return geometry(normalDotView) * geometry(normalDotLight);
}

Color fresnel(double viewDotHalf, const Color& baseColor, double metallic)
{
    const Color dielectric(0.04, 0.04, 0.04);
    const Color f0 = dielectric * (1.0 - metallic) + baseColor * metallic;
    const double factor = std::pow(1.0 - viewDotHalf, 5.0);
    return f0 + (Color(1.0, 1.0, 1.0) - f0) * factor;
}

Color pbrLighting(const Material& material, const PointLight& light,
                  const Color& baseColor, const Tuple& lightVector,
                  const Tuple& eyeVector, const Tuple& normalVector,
                  double visibility)
{
    // 输入向量均在世界空间且已归一化。roughness 限制在 [0.04, 1]，
    // 避免 GGX 分母在镜面极限下退化。
    const double roughness = std::clamp(material.roughness(), 0.04, 1.0);
    const double metallic = std::clamp(material.metallic(), 0.0, 1.0);
    const double normalDotView = std::max(dot(normalVector, eyeVector), 0.0);
    Color result = baseColor * light.intensity() * material.ambient();

    const double normalDotLight = std::max(dot(normalVector, lightVector), 0.0);
    if (normalDotLight <= 0.0 || visibility <= 0.0)
    {
        return result;
    }

    const Tuple halfVector = normalize(eyeVector + lightVector);
    const double normalDotHalf = std::max(dot(normalVector, halfVector), 0.0);
    const double viewDotHalf = std::max(dot(eyeVector, halfVector), 0.0);
    const Color fresnelValue = fresnel(viewDotHalf, baseColor, metallic);
    const Color diffuseWeight = (Color(1.0, 1.0, 1.0) - fresnelValue) * (1.0 - metallic);
    const Color diffuse = diffuseWeight * baseColor * (1.0 / kPi);
    const double distribution = ggxDistribution(normalDotHalf, roughness);
    const double geometry = smithGeometry(normalDotView, normalDotLight, roughness);
    const Color specular = fresnelValue * (distribution * geometry
        / std::max(4.0 * normalDotView * normalDotLight, 1e-6));
    return result + (diffuse + specular) * light.intensity()
        * normalDotLight * visibility;
}
}

PointLight::PointLight(const Tuple& position, const Color& intensity, LightType type,
                       const Tuple& direction, double inner, double outer)
    : position_(position), intensity_(intensity), type_(type),
      innerCosine_(std::cos(inner * kPi / 180.0)), outerCosine_(std::cos(outer * kPi / 180.0))
{
    const double length = magnitude(direction);
    if (std::isfinite(length) && length > 0.0)
    {
        direction_ = direction / length;
    }
}

LightSample PointLight::sample(const Tuple& from) const
{
    if (type_ == LightType::Directional)
    {
        return {-direction_, std::numeric_limits<double>::infinity(), 1.0};
    }

    const auto delta = position_ - from;
    const double distance = magnitude(delta);
    if (distance <= 0.0)
    {
        return {vector(0, 0, 0), 0.0, 0.0};
    }

    const auto toLight = delta / distance;
    if (type_ != LightType::Spot)
    {
        return {toLight, distance, 1.0};
    }

    // 与 GPU 的 smoothstep 一致，锥外保留材质环境光。
    const double t = std::clamp((dot(-toLight, direction_) - outerCosine_)
        / (innerCosine_ - outerCosine_), 0.0, 1.0);
    return {toLight, distance, t * t * (3.0 - 2.0 * t)};
}

Color lighting(const Material& material, const PointLight& light, const Tuple& position,
               const Tuple& eyeVector, const Tuple& normalVector, bool inShadow,
               const Shape* object)
{
    return lightingWithVisibility(material, light, position, eyeVector, normalVector,
                                  inShadow ? 0.0 : 1.0, object);
}

Color lightingWithVisibility(const Material& material, const PointLight& light,
                             const Tuple& position, const Tuple& eyeVector,
                             const Tuple& normalVector, double visibility,
                             const Shape* object)
{
    const auto sample = light.sample(position);
    visibility = std::clamp(visibility, 0.0, 1.0) * sample.cone;
    const Color surfaceColor = object ? material.colorAt(*object, position)
                                      : material.colorAt(position);

    if (material.pbrEnabled())
    {
        return pbrLighting(material, light, surfaceColor, sample.direction, eyeVector,
                           normalVector, visibility);
    }

    const Color effectiveColor = surfaceColor * light.intensity();
    const Color ambient = effectiveColor * material.ambient();

    const auto& lightVector = sample.direction;
    const double lightDotNormal = dot(lightVector, normalVector);

    if (lightDotNormal < 0.0)
    {
        return ambient;
    }

    const Color diffuse = effectiveColor * material.diffuse() * lightDotNormal * visibility;
    const Tuple reflectionVector = reflect(-lightVector, normalVector);
    const double reflectDotEye = dot(reflectionVector, eyeVector);

    if (reflectDotEye <= 0.0)
    {
        return ambient + diffuse;
    }

    const double factor = std::pow(reflectDotEye, material.shininess());
    const Color specular = light.intensity() * material.specular() * factor * visibility;
    return ambient + diffuse + specular;
}
}
