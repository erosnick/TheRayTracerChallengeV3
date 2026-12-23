#pragma once

#include "../Chapter3.Matrices/Matrix.h"

#include <cmath>

namespace raytracer
{
constexpr Matrix<4> translation(double x, double y, double z)
{
    // The last column applies translation only when w is nonzero.
    return Matrix<4>({
        {1, 0, 0, x},
        {0, 1, 0, y},
        {0, 0, 1, z},
        {0, 0, 0, 1}
    });
}

constexpr Matrix<4> scaling(double x, double y, double z)
{
    return Matrix<4>({
        {x, 0, 0, 0},
        {0, y, 0, 0},
        {0, 0, z, 0},
        {0, 0, 0, 1}
    });
}

// Angles are in radians.
inline Matrix<4> rotationX(double radians)
{
    const double c = std::cos(radians);
    const double s = std::sin(radians);

    return Matrix<4>({
        {1, 0, 0, 0},
        {0, c, -s, 0},
        {0, s, c, 0},
        {0, 0, 0, 1}
    });
}

inline Matrix<4> rotationY(double radians)
{
    const double c = std::cos(radians);
    const double s = std::sin(radians);

    return Matrix<4>({
        {c, 0, s, 0},
        {0, 1, 0, 0},
        {-s, 0, c, 0},
        {0, 0, 0, 1}
    });
}

inline Matrix<4> rotationZ(double radians)
{
    const double c = std::cos(radians);
    const double s = std::sin(radians);

    return Matrix<4>({
        {c, -s, 0, 0},
        {s, c, 0, 0},
        {0, 0, 1, 0},
        {0, 0, 0, 1}
    });
}

constexpr Matrix<4> shearing(double xy, double xz, double yx, double yz, double zx, double zy)
{
    return Matrix<4>({
        {1, xy, xz, 0},
        {yx, 1, yz, 0},
        {zx, zy, 1, 0},
        {0, 0, 0, 1}
    });
}

// Requires distinct points and a nonzero up vector that is not parallel to the view direction.
inline Matrix<4> viewTransform(const Tuple& from, const Tuple& to, const Tuple& up)
{
    const Tuple forward = normalize(to - from);
    const Tuple left = cross(forward, normalize(up));
    const Tuple trueUp = cross(left, forward);

    // Move the eye to the origin, then map the viewing direction to negative z.
    const Matrix<4> orientation({
        {left.x(), left.y(), left.z(), 0},
        {trueUp.x(), trueUp.y(), trueUp.z(), 0},
        {-forward.x(), -forward.y(), -forward.z(), 0},
        {0, 0, 0, 1}
    });

    return orientation * translation(-from.x(), -from.y(), -from.z());
}
}
