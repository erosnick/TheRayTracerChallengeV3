#pragma once

#include "../Chapter3.Matrices/Matrix.h"

namespace raytracer
{
class Ray
{
public:
    constexpr Ray(const Tuple& origin, const Tuple& direction)
        : origin_(origin), direction_(direction)
    {
    }

    constexpr const Tuple& origin() const { return origin_; }
    constexpr const Tuple& direction() const { return direction_; }

    constexpr Tuple position(double t) const
    {
        return origin_ + direction_ * t;
    }

    constexpr Ray transformed(const Matrix<4>& matrix) const
    {
        // Preserve the ray parameter under scaling by keeping the direction length.
        return {matrix * origin_, matrix * direction_};
    }

private:
    Tuple origin_;
    Tuple direction_;
};
}
