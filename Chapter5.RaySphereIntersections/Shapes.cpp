#include "Shapes.h"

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
    const Tuple localNormal = localNormalAt(inverse_ * worldPoint);
    const Tuple worldNormal = inverse_.transposed() * localNormal;

    // Normals use the inverse transpose and stay direction vectors.
    return normalize(vector(worldNormal.x(), worldNormal.y(), worldNormal.z()));
}

Ray Shape::localRay(const Ray& ray) const
{
    return ray.transformed(inverse_);
}

Intersections Shape::intersect(const Ray&) const
{
    return {};
}

Intersections Sphere::intersect(const Ray& ray) const
{
    const Ray local = localRay(ray);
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

Intersections Plane::intersect(const Ray& ray) const
{
    const Ray local = localRay(ray);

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
}
