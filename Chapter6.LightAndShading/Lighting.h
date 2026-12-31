#pragma once

#include "../Chapter5.RaySphereIntersections/Shapes.h"
#include "../Chapter10.Patterns/Patterns.h"

namespace raytracer
{
enum class LightType { Point, Directional, Spot };

// 采样方向从表面指向灯，平行光的查询距离为无穷。
struct LightSample
{
    Tuple direction;
    double distance;
    double cone;
};

class PointLight
{
public:
    constexpr PointLight(const Tuple& position, const Color& intensity)
        : position_(position), intensity_(intensity)
    {
    }

    PointLight(const Tuple& position, const Color& intensity, LightType type,
               const Tuple& direction, double inner, double outer);
    LightSample sample(const Tuple& from) const;

    constexpr const Tuple& position() const { return position_; }
    constexpr const Color& intensity() const { return intensity_; }

private:
    Tuple position_;
    Color intensity_;
    LightType type_ = LightType::Point;
    Tuple direction_ = vector(0, -1, 0);
    double innerCosine_ = 1.0;
    double outerCosine_ = 0.0;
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
