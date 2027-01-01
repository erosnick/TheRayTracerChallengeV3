#pragma once

#include "Intersection.h"
#include "Ray.h"

#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace raytracer
{
class Group;
class Pattern;
class Shape;

class Material
{
public:
    Material() = default;
    Material(const Material& other);
    Material& operator=(const Material& other);
    Material(Material&&) noexcept = default;
    Material& operator=(Material&&) noexcept = default;

    const Color& color() const { return color_; }
    double ambient() const { return ambient_; }
    double diffuse() const { return diffuse_; }
    double specular() const { return specular_; }
    double shininess() const { return shininess_; }
    double reflective() const { return reflective_; }
    double transparency() const { return transparency_; }
    double refractiveIndex() const { return refractiveIndex_; }
    bool pbrEnabled() const { return pbrEnabled_; }
    double metallic() const { return metallic_; }
    double roughness() const { return roughness_; }

    void setColor(const Color& color) { color_ = color; }
    void setAmbient(double ambient) { ambient_ = ambient; }
    void setDiffuse(double diffuse) { diffuse_ = diffuse; }
    void setSpecular(double specular) { specular_ = specular; }
    void setShininess(double shininess) { shininess_ = shininess; }
    void setReflective(double reflective) { reflective_ = reflective; }
    void setTransparency(double transparency) { transparency_ = transparency; }
    void setRefractiveIndex(double index) { refractiveIndex_ = index; }
    void setPbrEnabled(bool enabled) { pbrEnabled_ = enabled; }
    void setMetallic(double metallic) { metallic_ = metallic; }
    void setRoughness(double roughness) { roughness_ = roughness; }
    void setPattern(std::function<Color(const Tuple&)> pattern);
    void setPattern(std::shared_ptr<const Pattern> pattern);
    Color colorAt(const Tuple& position) const;
    Color colorAt(const Shape& shape, const Tuple& worldPoint) const;

    bool operator==(const Material& other) const
    {
        return color_ == other.color_ && ambient_ == other.ambient_
            && diffuse_ == other.diffuse_ && specular_ == other.specular_
            && shininess_ == other.shininess_ && reflective_ == other.reflective_
            && transparency_ == other.transparency_
            && refractiveIndex_ == other.refractiveIndex_
            && pbrEnabled_ == other.pbrEnabled_ && metallic_ == other.metallic_
            && roughness_ == other.roughness_;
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
    bool pbrEnabled_ = false;
    double metallic_ = 0.0;
    double roughness_ = 0.5;
    std::function<Color(const Tuple&)> pattern_;
    std::shared_ptr<const Pattern> patternObject_;
};

class Shape
{
    friend class Group;

public:
    virtual ~Shape() = default;

    const Matrix<4>& transform() const { return transform_; }
    void setTransform(const Matrix<4>& transform);

    const Material& material() const { return material_; }
    void setMaterial(const Material& material) { material_ = material; }

    virtual Intersections intersect(const Ray& ray) const;
    Tuple normalAt(const Tuple& worldPoint) const;
    const Shape* parent() const { return parent_; }
    Tuple worldToObject(const Tuple& worldPoint) const;
    Tuple normalToWorld(const Tuple& objectNormal) const;

protected:
    Ray localRay(const Ray& ray) const;
    virtual Intersections localIntersect(const Ray& ray) const;
    virtual Tuple localNormalAt(const Tuple& localPoint) const = 0;
    void setParent(Shape* parent) { parent_ = parent; }

private:
    Matrix<4> transform_ = Matrix<4>::identity();
    Matrix<4> inverse_ = Matrix<4>::identity();
    Material material_;
    Shape* parent_ = nullptr;
};

class Sphere final : public Shape
{
private:
    Tuple localNormalAt(const Tuple& localPoint) const override;
    Intersections localIntersect(const Ray& ray) const override;
};

Sphere glassSphere();

class Cube final : public Shape
{
private:
    Tuple localNormalAt(const Tuple& localPoint) const override;
    Intersections localIntersect(const Ray& local) const override;
};

class Plane final : public Shape
{
public:
    Plane() = default;
    Plane(double halfWidth, double halfDepth)
        : finite_(true), halfWidth_(halfWidth), halfDepth_(halfDepth)
    {
    }

private:
    Tuple localNormalAt(const Tuple& localPoint) const override;
    Intersections localIntersect(const Ray& ray) const override;

    bool finite_ = false;
    double halfWidth_ = 0.5;
    double halfDepth_ = 0.5;
};

// 同一闭合网格的三角形共享介质标识。
class MeshMedium final {};

class Triangle final : public Shape
{
public:
    Triangle(const Tuple& a, const Tuple& b, const Tuple& c,
             std::shared_ptr<const MeshMedium> medium = {})
        : a_(a), b_(b), c_(c), medium_(std::move(medium))
    {
    }

private:
    Tuple localNormalAt(const Tuple& localPoint) const override;
    Intersections localIntersect(const Ray& ray) const override;

    Tuple a_;
    Tuple b_;
    Tuple c_;
    std::shared_ptr<const MeshMedium> medium_;
};

class TestShape final : public Shape
{
public:
    const std::optional<Ray>& savedRay() const { return savedRay_; }

private:
    Tuple localNormalAt(const Tuple& localPoint) const override;
    Intersections localIntersect(const Ray& ray) const override;

    mutable std::optional<Ray> savedRay_;
};

class Group final : public Shape
{
public:
    void addChild(Shape& child);
    const std::vector<Shape*>& children() const { return children_; }

private:
    Tuple localNormalAt(const Tuple&) const override;
    Intersections localIntersect(const Ray& ray) const override;

    std::vector<Shape*> children_;
};
}
