#pragma once

#include "Intersection.h"
#include "Ray.h"

namespace raytracer
{
class Material
{
public:
    double ambient() const { return ambient_; }
    double transparency() const { return transparency_; }
    double refractiveIndex() const { return refractiveIndex_; }

    void setAmbient(double ambient) { ambient_ = ambient; }
    void setTransparency(double transparency) { transparency_ = transparency; }
    void setRefractiveIndex(double index) { refractiveIndex_ = index; }

    bool operator==(const Material& other) const = default;

private:
    double ambient_ = 0.1;
    double transparency_ = 0.0;
    double refractiveIndex_ = detail::airIndex;
};

class Shape
{
public:
    virtual ~Shape() = default;

    const Matrix<4>& transform() const { return transform_; }
    void setTransform(const Matrix<4>& transform);

    const Material& material() const { return material_; }
    void setMaterial(const Material& material) { material_ = material; }

    Tuple normalAt(const Tuple& worldPoint) const;

protected:
    Ray localRay(const Ray& ray) const;

private:
    virtual Tuple localNormalAt(const Tuple& localPoint) const = 0;

    Matrix<4> transform_ = Matrix<4>::identity();
    Matrix<4> inverse_ = Matrix<4>::identity();
    Material material_;
};

class Sphere final : public Shape
{
public:
    Intersections intersect(const Ray& ray) const &;
    Intersections intersect(const Ray&) const && = delete;

private:
    Tuple localNormalAt(const Tuple& localPoint) const override;
};

Sphere glassSphere();

class Plane final : public Shape
{
private:
    Tuple localNormalAt(const Tuple& localPoint) const override;
};

class Triangle final : public Shape
{
public:
    Triangle(const Tuple& a, const Tuple& b, const Tuple& c)
        : a_(a), b_(b), c_(c)
    {
    }

private:
    Tuple localNormalAt(const Tuple& localPoint) const override;

    Tuple a_;
    Tuple b_;
    Tuple c_;
};
}
