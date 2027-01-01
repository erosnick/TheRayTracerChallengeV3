#include "Shapes.h"

#include "../Chapter10.Patterns/Patterns.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace raytracer
{
namespace
{
constexpr Tuple sphereCenter = point(0, 0, 0);
constexpr double radiusSquared = 1.0;
constexpr double glassIndex = 1.5;
constexpr double cubeMin = -1.0;
constexpr double cubeMax = 1.0;

std::pair<double, double> checkAxis(double origin, double direction)
{
    if (std::abs(direction) < detail::epsilon)
    {
        return {(origin < cubeMin || origin > cubeMax)
                    ? std::numeric_limits<double>::infinity()
                    : -std::numeric_limits<double>::infinity(),
                (origin < cubeMin || origin > cubeMax)
                    ? -std::numeric_limits<double>::infinity()
                    : std::numeric_limits<double>::infinity()};
    }

    const double first = (cubeMin - origin) / direction;
    const double second = (cubeMax - origin) / direction;
    return {std::min(first, second), std::max(first, second)};
}
}

Material::Material(const Material& other)
    : color_(other.color_),
      ambient_(other.ambient_),
      diffuse_(other.diffuse_),
      specular_(other.specular_),
      shininess_(other.shininess_),
      reflective_(other.reflective_),
      transparency_(other.transparency_),
      refractiveIndex_(other.refractiveIndex_),
      pbrEnabled_(other.pbrEnabled_),
      metallic_(other.metallic_),
      roughness_(other.roughness_),
      pattern_(other.pattern_),
      patternObject_(other.patternObject_ ? other.patternObject_->clone() : nullptr)
{
}

Material& Material::operator=(const Material& other)
{
    if (this == &other)
    {
        return *this;
    }

    Material copy(other);
    color_ = copy.color_;
    ambient_ = copy.ambient_;
    diffuse_ = copy.diffuse_;
    specular_ = copy.specular_;
    shininess_ = copy.shininess_;
    reflective_ = copy.reflective_;
    transparency_ = copy.transparency_;
    refractiveIndex_ = copy.refractiveIndex_;
    pbrEnabled_ = copy.pbrEnabled_;
    metallic_ = copy.metallic_;
    roughness_ = copy.roughness_;
    pattern_ = std::move(copy.pattern_);
    patternObject_ = std::move(copy.patternObject_);
    return *this;
}

void Material::setPattern(std::function<Color(const Tuple&)> pattern)
{
    pattern_ = std::move(pattern);
    patternObject_.reset();
}

void Material::setPattern(std::shared_ptr<const Pattern> pattern)
{
    patternObject_ = pattern ? pattern->clone() : nullptr;
    pattern_ = {};
}

Color Material::colorAt(const Tuple& position) const
{
    if (patternObject_)
    {
        return patternObject_->at(position);
    }

    return pattern_ ? pattern_(position) : color_;
}

Color Material::colorAt(const Shape& shape, const Tuple& worldPoint) const
{
    if (patternObject_)
    {
        return patternObject_->atShape(shape, worldPoint);
    }

    return colorAt(worldPoint);
}

void Shape::setTransform(const Matrix<4>& transform)
{
    // Update both matrices only after inversion succeeds.
    inverse_ = transform.inverse();
    transform_ = transform;
}

Tuple Shape::normalAt(const Tuple& worldPoint) const
{
    return normalToWorld(localNormalAt(worldToObject(worldPoint)));
}

Ray Shape::localRay(const Ray& ray) const
{
    return ray.transformed(inverse_);
}

Intersections Shape::intersect(const Ray& ray) const
{
    return localIntersect(localRay(ray));
}

Intersections Shape::localIntersect(const Ray&) const
{
    return {};
}

Tuple Shape::worldToObject(const Tuple& worldPoint) const
{
    const Tuple parentPoint = parent_ ? parent_->worldToObject(worldPoint) : worldPoint;
    return inverse_ * parentPoint;
}

Tuple Shape::normalToWorld(const Tuple& objectNormal) const
{
    const Tuple worldNormal = inverse_.transposed() * objectNormal;
    const Tuple direction = vector(worldNormal.x(), worldNormal.y(), worldNormal.z());

    return parent_ ? parent_->normalToWorld(direction) : normalize(direction);
}

Intersections Sphere::localIntersect(const Ray& local) const
{
    const Tuple offset = local.origin() - sphereCenter;
    const double a = dot(local.direction(), local.direction());

    if (a == 0.0)
    {
        return {};
    }

    // Use half of the linear coefficient for the unit sphere quadratic.
    const double halfB = dot(local.direction(), offset);
    const double c = dot(offset, offset) - radiusSquared;
    const double discriminant = halfB * halfB - a * c;

    if (discriminant < 0.0)
    {
        return {};
    }

    const double root = std::sqrt(discriminant);
    return {{(-halfB - root) / a, *this}, {(-halfB + root) / a, *this}};
}

Tuple Sphere::localNormalAt(const Tuple& localPoint) const
{
    return localPoint - sphereCenter;
}

Sphere glassSphere()
{
    Sphere sphere;
    Material material;
    material.setTransparency(1.0);
    material.setRefractiveIndex(glassIndex);
    sphere.setMaterial(material);

    return sphere;
}

Intersections Cube::localIntersect(const Ray& local) const
{
    const auto x = checkAxis(local.origin().x(), local.direction().x());
    const auto y = checkAxis(local.origin().y(), local.direction().y());
    const auto z = checkAxis(local.origin().z(), local.direction().z());
    const double minimum = std::max({x.first, y.first, z.first});
    const double maximum = std::min({x.second, y.second, z.second});
    if (minimum > maximum)
    {
        return {};
    }

    return {{minimum, *this}, {maximum, *this}};
}

Tuple Cube::localNormalAt(const Tuple& localPoint) const
{
    const double maximum = std::max({std::abs(localPoint.x()),
                                     std::abs(localPoint.y()),
                                     std::abs(localPoint.z())});
    if (maximum == std::abs(localPoint.x()))
    {
        return vector(localPoint.x(), 0, 0);
    }
    if (maximum == std::abs(localPoint.y()))
    {
        return vector(0, localPoint.y(), 0);
    }
    return vector(0, 0, localPoint.z());
}

Tuple Plane::localNormalAt(const Tuple&) const
{
    return vector(0, 1, 0);
}

Intersections Plane::localIntersect(const Ray& local) const
{
    if (std::abs(local.direction().y()) < detail::epsilon)
    {
        return {};
    }

    const double distance = -local.origin().y() / local.direction().y();
    if (finite_)
    {
        const Tuple position = local.origin() + local.direction() * distance;
        if (std::abs(position.x()) > halfWidth_ || std::abs(position.z()) > halfDepth_)
        {
            return {};
        }
    }

    return {{distance, *this}};
}

Tuple Triangle::localNormalAt(const Tuple&) const
{
    return cross(b_ - a_, c_ - a_);
}

Intersections Triangle::localIntersect(const Ray& ray) const
{
    constexpr double epsilon = detail::epsilon;
    const Tuple edge1 = b_ - a_;
    const Tuple edge2 = c_ - a_;
    const Tuple directionCross = cross(ray.direction(), edge2);
    const double determinant = dot(edge1, directionCross);
    if (std::abs(determinant) < epsilon)
    {
        return {};
    }

    const double inverse = 1.0 / determinant;
    const Tuple originDelta = ray.origin() - a_;
    const double u = inverse * dot(originDelta, directionCross);
    if (u < 0.0 || u > 1.0)
    {
        return {};
    }

    const Tuple originCross = cross(originDelta, edge1);
    const double v = inverse * dot(ray.direction(), originCross);
    if (v < 0.0 || u + v > 1.0)
    {
        return {};
    }

    Intersection hit(inverse * dot(edge2, originCross), *this, u, v);
    hit.medium_ = medium_.get();
    // 正行列式表示射线与绕序定义的外法线反向，即进入网格。
    hit.entering_ = determinant > 0.0;
    return {hit};
}

Tuple TestShape::localNormalAt(const Tuple& localPoint) const
{
    return vector(localPoint.x(), localPoint.y(), localPoint.z());
}

Intersections TestShape::localIntersect(const Ray& ray) const
{
    savedRay_ = ray;
    return {};
}

void Group::addChild(Shape& child)
{
    child.setParent(this);
    children_.push_back(&child);
}

Tuple Group::localNormalAt(const Tuple&) const
{
    return vector(0, 0, 0);
}

Intersections Group::localIntersect(const Ray& ray) const
{
    Intersections result;

    for (const Shape* child : children_)
    {
        Intersections intersections = child->intersect(ray);
        result.insert(result.end(), intersections.begin(), intersections.end());
    }

    std::sort(result.begin(), result.end(), [](const Intersection& a, const Intersection& b)
    {
        return a.t() < b.t();
    });

    return result;
}
}
