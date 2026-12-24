#include "Shapes.h"

#include <algorithm>
#include <cmath>

namespace raytracer
{
namespace
{
constexpr Tuple sphereCenter = point(0, 0, 0);
constexpr double radiusSquared = 1.0;
constexpr double glassIndex = 1.5;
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

    return {{-local.origin().y() / local.direction().y(), *this}};
}

Tuple Triangle::localNormalAt(const Tuple&) const
{
    return cross(c_ - a_, b_ - a_);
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
