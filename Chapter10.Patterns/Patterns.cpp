#include "Patterns.h"

#include "../Chapter5.RaySphereIntersections/Shapes.h"

#include <cmath>

namespace raytracer
{
namespace
{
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
    return localAt(point);
}

Color Pattern::atShape(const Shape& shape, const Tuple& worldPoint) const
{
    // Convert world coordinates through object space into pattern space.
    const Tuple objectPoint = shape.worldToObject(worldPoint);
    return localAt(inverse_ * objectPoint);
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
