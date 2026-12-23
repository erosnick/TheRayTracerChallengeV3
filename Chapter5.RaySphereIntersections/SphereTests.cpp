#include "Shapes.h"
#include "../Chapter4.Transformations/Transformations.h"

#include <catch_amalgamated.hpp>
#include <numbers>

using namespace raytracer;

namespace
{
constexpr auto positiveZ = vector(0, 0, 1);
constexpr Ray rayFromFront(point(0, 0, -5), positiveZ);
constexpr double diagonal = std::numbers::sqrt3 / 3.0;
constexpr auto diagonalPoint = point(diagonal, diagonal, diagonal);
}

SCENARIO("A ray intersects a sphere at two points")
{
    const Sphere sphere;
    const auto xs = sphere.intersect(rayFromFront);

    REQUIRE(xs.size() == 2);
    CHECK(xs[0].t() == 4.0);
    CHECK(xs[1].t() == 6.0);
}

SCENARIO("A ray intersects a sphere at a tangent")
{
    const Sphere sphere;
    const Ray ray(point(0, 1, -5), positiveZ);
    const auto xs = sphere.intersect(ray);

    REQUIRE(xs.size() == 2);
    CHECK(xs[0].t() == 5.0);
    CHECK(xs[1].t() == 5.0);
}

SCENARIO("A ray misses a sphere")
{
    const Sphere sphere;
    const Ray ray(point(0, 2, -5), positiveZ);

    CHECK(sphere.intersect(ray).empty());
}

SCENARIO("A ray originates inside a sphere")
{
    const Sphere sphere;
    const Ray ray(point(0, 0, 0), positiveZ);
    const auto xs = sphere.intersect(ray);

    REQUIRE(xs.size() == 2);
    CHECK(xs[0].t() == -1.0);
    CHECK(xs[1].t() == 1.0);
}

SCENARIO("A sphere is behind a ray")
{
    const Sphere sphere;
    const Ray ray(point(0, 0, 5), positiveZ);
    const auto xs = sphere.intersect(ray);

    REQUIRE(xs.size() == 2);
    CHECK(xs[0].t() == -6.0);
    CHECK(xs[1].t() == -4.0);
}

SCENARIO("Intersect sets the object on the intersection")
{
    const Sphere sphere;
    const auto xs = sphere.intersect(rayFromFront);

    REQUIRE(xs.size() == 2);
    CHECK(&xs[0].object() == &sphere);
    CHECK(&xs[1].object() == &sphere);
}

SCENARIO("A sphere's default transformation")
{
    const Sphere sphere;

    CHECK(sphere.transform() == Matrix<4>::identity());
}

SCENARIO("Changing a sphere's transformation")
{
    Sphere sphere;
    const auto transform = translation(2, 3, 4);
    sphere.setTransform(transform);

    CHECK(sphere.transform() == transform);
}

SCENARIO("Intersecting a scaled sphere with a ray")
{
    Sphere sphere;
    sphere.setTransform(scaling(2, 2, 2));
    const auto xs = sphere.intersect(rayFromFront);

    REQUIRE(xs.size() == 2);
    CHECK(xs[0].t() == 3.0);
    CHECK(xs[1].t() == 7.0);
}

SCENARIO("Intersecting a translated sphere with a ray")
{
    Sphere sphere;
    sphere.setTransform(translation(5, 0, 0));

    CHECK(sphere.intersect(rayFromFront).empty());
}

SCENARIO("The normal on a sphere at a point on the x axis")
{
    const Sphere sphere;

    CHECK(sphere.normalAt(point(1, 0, 0)) == vector(1, 0, 0));
}

SCENARIO("The normal on a sphere at a point on the y axis")
{
    const Sphere sphere;

    CHECK(sphere.normalAt(point(0, 1, 0)) == vector(0, 1, 0));
}

SCENARIO("The normal on a sphere at a point on the z axis")
{
    const Sphere sphere;

    CHECK(sphere.normalAt(point(0, 0, 1)) == positiveZ);
}

SCENARIO("The normal on a sphere at a nonaxial point")
{
    const Sphere sphere;

    CHECK(sphere.normalAt(diagonalPoint) == vector(diagonal, diagonal, diagonal));
}

SCENARIO("The normal is a normalized vector")
{
    const Sphere sphere;
    const Tuple normal = sphere.normalAt(diagonalPoint);

    CHECK(normal == normalize(normal));
}

SCENARIO("Computing the normal on a translated sphere")
{
    Sphere sphere;
    sphere.setTransform(translation(0, 1, 0));

    CHECK(sphere.normalAt(point(0, 1.70711, -0.70711)) == vector(0, 0.70711, -0.70711));
}

SCENARIO("Computing the normal on a transformed sphere")
{
    Sphere sphere;
    sphere.setTransform(scaling(1, 0.5, 1) * rotationZ(std::numbers::pi / 5.0));
    const double component = std::numbers::sqrt2 / 2.0;

    CHECK(sphere.normalAt(point(0, component, -component)) == vector(0, 0.97014, -0.24254));
}

SCENARIO("A sphere has a default material")
{
    const Sphere sphere;

    CHECK(sphere.material() == Material());
}

SCENARIO("A sphere may be assigned a material")
{
    Sphere sphere;
    Material material;
    material.setAmbient(1.0);
    sphere.setMaterial(material);

    CHECK(sphere.material() == material);
}

SCENARIO("A helper for producing a sphere with a glassy material")
{
    const Sphere sphere = glassSphere();

    CHECK(sphere.transform() == Matrix<4>::identity());
    CHECK(sphere.material().transparency() == 1.0);
    CHECK(sphere.material().refractiveIndex() == 1.5);
}
