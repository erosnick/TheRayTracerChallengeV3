#include "Lighting.h"

#include <algorithm>
#include <cmath>

namespace raytracer
{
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
    visibility = std::clamp(visibility, 0.0, 1.0);
    const Color surfaceColor = object ? material.colorAt(*object, position)
                                      : material.colorAt(position);
    const Color effectiveColor = surfaceColor * light.intensity();
    const Color ambient = effectiveColor * material.ambient();

    const Tuple lightVector = normalize(light.position() - position);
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
