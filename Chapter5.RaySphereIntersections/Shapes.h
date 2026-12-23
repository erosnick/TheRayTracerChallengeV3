#pragma once

#include "Intersection.h"
#include "Ray.h"

#include <functional>
#include <optional>
#include <utility>

namespace raytracer
{
class Material
{
public:
    const Color& color() const { return color_; }
    double ambient() const { return ambient_; }
    double diffuse() const { return diffuse_; }
    double specular() const { return specular_; }
    double shininess() const { return shininess_; }
    double reflective() const { return reflective_; }
    double transparency() const { return transparency_; }
    double refractiveIndex() const { return refractiveIndex_; }

    void setColor(const Color& color) { color_ = color; }
    void setAmbient(double ambient) { ambient_ = ambient; }
    void setDiffuse(double diffuse) { diffuse_ = diffuse; }
    void setSpecular(double specular) { specular_ = specular; }
    void setShininess(double shininess) { shininess_ = shininess; }
    void setReflective(double reflective) { reflective_ = reflective; }
    void setTransparency(double transparency) { transparency_ = transparency; }
    void setRefractiveIndex(double index) { refractiveIndex_ = index; }
    void setPattern(std::function<Color(const Tuple&)> pattern) { pattern_ = std::move(pattern); }
    Color colorAt(const Tuple& position) const
    {
        return pattern_ ? pattern_(position) : color_;
    }

    bool operator==(const Material& other) const
    {
        return color_ == other.color_ && ambient_ == other.ambient_
            && diffuse_ == other.diffuse_ && specular_ == other.specular_
            && shininess_ == other.shininess_ && reflective_ == other.reflective_
            && transparency_ == other.transparency_
            && refractiveIndex_ == other.refractiveIndex_;
    }

private:
    Color color_ = Color(1, 1, 1);
    double ambient_ = 0.1;
    double diffuse_ = 0.9;
    double specular_ = 0.9;
    double shininess_ = 200.0;
    double reflective_ = 0.0;
    double transparency_ = 0.0;
    double refractiveIndex_ = detail::airIndex;
    std::function<Color(const Tuple&)> pattern_;
};

class Shape
{
public:
    virtual ~Shape() = default;

    const Matrix<4>& transform() const { return transform_; }
    void setTransform(const Matrix<4>& transform);

    const Material& material() const { return material_; }
    void setMaterial(const Material& material) { material_ = material; }

    virtual Intersections intersect(const Ray& ray) const;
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
    Intersections intersect(const Ray& ray) const override;

private:
    Tuple localNormalAt(const Tuple& localPoint) const override;
};

Sphere glassSphere();

class Plane final : public Shape
{
public:
    Intersections intersect(const Ray& ray) const override;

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
