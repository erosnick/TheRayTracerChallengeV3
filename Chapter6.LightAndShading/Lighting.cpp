#include "Lighting.h"

#include <cmath>

namespace raytracer
{
Color StripePattern::operator()(const Tuple& point) const
{
    const auto stripe = static_cast<long long>(std::floor(point.x()));
    return stripe % 2 == 0 ? first_ : second_;
}

Color lighting(const Material& material, const PointLight& light, const Tuple& position,
               const Tuple& eyeVector, const Tuple& normalVector, bool inShadow)
{
    const Color effectiveColor = material.colorAt(position) * light.intensity();
    const Color ambient = effectiveColor * material.ambient();

    if (inShadow)
    {
        return ambient;
    }

    const Tuple lightVector = normalize(light.position() - position);
    const double lightDotNormal = dot(lightVector, normalVector);

    if (lightDotNormal < 0.0)
    {
        return ambient;
    }

    const Color diffuse = effectiveColor * material.diffuse() * lightDotNormal;
    const Tuple reflectionVector = reflect(-lightVector, normalVector);
    const double reflectDotEye = dot(reflectionVector, eyeVector);

    if (reflectDotEye <= 0.0)
    {
        return ambient + diffuse;
    }

    const double factor = std::pow(reflectDotEye, material.shininess());
    const Color specular = light.intensity() * material.specular() * factor;
    return ambient + diffuse + specular;
}
}
