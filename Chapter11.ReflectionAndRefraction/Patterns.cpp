#include "Patterns.h"

#include "../Chapter5.RaySphereIntersections/Shapes.h"

#include <cmath>

namespace raytracer
{
namespace
{
int perm(int index)
{
    return permutation[index & 255];
}

double fade(double t)
{
    return t * t * t * (t * (t * 6 - 15) + 10);
}

// The low four hash bits select a signed pair of coordinate axes.
double gradient(int hash, double x, double y, double z)
{
    const int h = hash & 15;
    const double u = h < 8 ? x : y;
    const double v = h < 4 ? y : (h == 12 || h == 14 ? x : z);
    return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
}

double noise(double x, double y, double z)
{
    const auto cell = [](double value)
    {
        return static_cast<int>(std::fmod(std::floor(value), permutation.size()));
    };

    const int i = cell(x);
    const int j = cell(y);
    const int k = cell(z);
    x -= std::floor(x);
    y -= std::floor(y);
    z -= std::floor(z);

    // Interpolate the four X edges, then along Y and Z.
    const double u = fade(x);
    const double v = fade(y);
    const auto edge = [&](int dy, int dz)
    {
        const int a = perm(perm(perm(i) + j + dy) + k + dz);
        const int b = perm(perm(perm(i + 1) + j + dy) + k + dz);
        return std::lerp(gradient(a, x, y - dy, z - dz),
            gradient(b, x - 1, y - dy, z - dz), u);
    };

    return std::lerp(std::lerp(edge(0, 0), edge(1, 0), v),
        std::lerp(edge(0, 1), edge(1, 1), v), fade(z));
}

Tuple perturb(const Tuple& p, const Perlin& settings, bool plane)
{
    if (!settings.enabled() || settings.strength() == 0)
    {
        return p;
    }

    // Sample different slices for each axis. Keep plane checkers on one Y layer.
    const double x = p.x() * settings.frequency();
    const double y = p.y() * settings.frequency();
    const double z = p.z() * settings.frequency();
    const double dy = plane ? 0 : noise(x, y, z + permutation[0]);
    return p + vector(noise(x, y, z), dy, noise(x, y, z + permutation[1])) * settings.strength();
}

bool evenCell(double cell)
{
    return std::fmod(cell, 2.0) == 0.0;
}
}

void Pattern::setTransform(const Matrix<4>& transform)
{
    // Keep the current transform if inversion fails.
    const Matrix<4> inverse = transform.inverse();
    inverse_ = inverse;
    transform_ = transform;
}

Color Pattern::at(const Tuple& point) const
{
    return localAt(perturb(point, perlin_, false));
}

Color Pattern::atShape(const Shape& shape, const Tuple& worldPoint) const
{
    // Convert world coordinates through object space into pattern space.
    Tuple objectPoint = shape.worldToObject(worldPoint);
    const bool plane = perlin_.enabled() && perlin_.strength() > 0 && dynamic_cast<const Plane*>(&shape);
    if (plane)
    {
        objectPoint = point(objectPoint.x(), 0, objectPoint.z());
    }

    return localAt(perturb(inverse_ * objectPoint, perlin_, plane));
}

std::shared_ptr<const Pattern> StripePattern::clone() const
{
    return std::make_shared<StripePattern>(*this);
}

std::shared_ptr<const Pattern> GradientPattern::clone() const
{
    return std::make_shared<GradientPattern>(*this);
}

std::shared_ptr<const Pattern> RingPattern::clone() const
{
    return std::make_shared<RingPattern>(*this);
}

std::shared_ptr<const Pattern> CheckersPattern::clone() const
{
    return std::make_shared<CheckersPattern>(*this);
}

std::shared_ptr<const Pattern> TestPattern::clone() const
{
    return std::make_shared<TestPattern>(*this);
}

Color StripePattern::localAt(const Tuple& point) const
{
    return evenCell(std::floor(point.x())) ? a() : b();
}

Color GradientPattern::localAt(const Tuple& point) const
{
    const double fraction = point.x() - std::floor(point.x());
    return a() + (b() - a()) * fraction;
}

Color RingPattern::localAt(const Tuple& point) const
{
    const double radius = std::sqrt(point.x() * point.x() + point.z() * point.z());
    return evenCell(std::floor(radius)) ? a() : b();
}

Color CheckersPattern::localAt(const Tuple& point) const
{
    const double cell = std::floor(point.x()) + std::floor(point.y())
        + std::floor(point.z());
    return evenCell(cell) ? a() : b();
}

Color TestPattern::localAt(const Tuple& point) const
{
    return Color(point.x(), point.y(), point.z());
}

StripePattern stripePattern(const Color& a, const Color& b)
{
    return StripePattern(a, b);
}

GradientPattern gradientPattern(const Color& a, const Color& b)
{
    return GradientPattern(a, b);
}

RingPattern ringPattern(const Color& a, const Color& b)
{
    return RingPattern(a, b);
}

CheckersPattern checkersPattern(const Color& a, const Color& b)
{
    return CheckersPattern(a, b);
}

TestPattern testPattern()
{
    return TestPattern();
}
}
