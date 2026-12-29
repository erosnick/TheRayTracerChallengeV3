#pragma once

#include <memory>

#include "../Chapter10.Patterns/Perlin.h"

#include "../Chapter3.Matrices/Matrix.h"

namespace raytracer
{
class Shape;

class Pattern
{
    friend class Material;

public:
    virtual ~Pattern() = default;

    const Color& a() const { return a_; }
    const Color& b() const { return b_; }
    const Matrix<4>& transform() const { return transform_; }

    Perlin& perlin() { return perlin_; }
    const Perlin& perlin() const { return perlin_; }

    void setTransform(const Matrix<4>& transform);
    virtual Color at(const Tuple& point) const;
    Color operator()(const Tuple& point) const { return at(point); }
    virtual Color atShape(const Shape& shape, const Tuple& worldPoint) const;

protected:
    Pattern(const Color& a, const Color& b) : a_(a), b_(b) {}
    virtual Color localAt(const Tuple& point) const = 0;

private:
    virtual std::shared_ptr<const Pattern> clone() const = 0;

    Perlin perlin_;
    Color a_;
    Color b_;
    Matrix<4> transform_ = Matrix<4>::identity();
    Matrix<4> inverse_ = Matrix<4>::identity();
};

class StripePattern final : public Pattern
{
public:
    StripePattern(const Color& a, const Color& b) : Pattern(a, b) {}

private:
    std::shared_ptr<const Pattern> clone() const override;
    Color localAt(const Tuple& point) const override;
};

class GradientPattern final : public Pattern
{
public:
    GradientPattern(const Color& a, const Color& b) : Pattern(a, b) {}

private:
    std::shared_ptr<const Pattern> clone() const override;
    Color localAt(const Tuple& point) const override;
};

class RingPattern final : public Pattern
{
public:
    RingPattern(const Color& a, const Color& b) : Pattern(a, b) {}

private:
    std::shared_ptr<const Pattern> clone() const override;
    Color localAt(const Tuple& point) const override;
};

class CheckersPattern final : public Pattern
{
public:
    CheckersPattern(const Color& a, const Color& b) : Pattern(a, b) {}

private:
    std::shared_ptr<const Pattern> clone() const override;
    Color localAt(const Tuple& point) const override;
};

class TestPattern final : public Pattern
{
public:
    TestPattern() : Pattern(Color(0, 0, 0), Color(0, 0, 0)) {}

private:
    std::shared_ptr<const Pattern> clone() const override;
    Color localAt(const Tuple& point) const override;
};

StripePattern stripePattern(const Color& a, const Color& b);
GradientPattern gradientPattern(const Color& a, const Color& b);
RingPattern ringPattern(const Color& a, const Color& b);
CheckersPattern checkersPattern(const Color& a, const Color& b);
TestPattern testPattern();
}
