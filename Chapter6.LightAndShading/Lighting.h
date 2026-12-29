#pragma once

#include "../Chapter5.RaySphereIntersections/Shapes.h"
#include "../Chapter10.Patterns/Patterns.h"

namespace raytracer
{
class PointLight
{
public:
    constexpr PointLight(const Tuple& position, const Color& intensity)
        : position_(position), intensity_(intensity)
    {
    }

    constexpr const Tuple& position() const { return position_; }
    constexpr const Color& intensity() const { return intensity_; }

private:
    Tuple position_;
    Color intensity_;
};

constexpr PointLight pointLight(const Tuple& position, const Color& intensity)
{
    return {position, intensity};
}

Color lighting(const Material& material, const PointLight& light, const Tuple& position,
               const Tuple& eyeVector, const Tuple& normalVector, bool inShadow = false,
               const Shape* object = nullptr);

Color lightingWithVisibility(const Material& material, const PointLight& light,
                             const Tuple& position, const Tuple& eyeVector,
                             const Tuple& normalVector, double visibility,
                             const Shape* object = nullptr);
}
