#include "../Chapter5.RaySphereIntersections/Shapes.h"

#include <catch_amalgamated.hpp>

using namespace raytracer;

SCENARIO("The normal of a plane is constant everywhere")
{
    const Plane plane;

    CHECK(plane.normalAt(point(0, 0, 0)) == vector(0, 1, 0));
    CHECK(plane.normalAt(point(10, 0, -10)) == vector(0, 1, 0));
    CHECK(plane.normalAt(point(-5, 0, 150)) == vector(0, 1, 0));
}

SCENARIO("Intersect with a ray parallel to the plane")
{
    const Plane plane;
    const Ray ray(point(0, 10, 0), vector(0, 0, 1));

    CHECK(plane.intersect(ray).empty());
}

SCENARIO("Intersect with a coplanar ray")
{
    const Plane plane;
    const Ray ray(point(0, 0, 0), vector(0, 0, 1));

    CHECK(plane.intersect(ray).empty());
}

SCENARIO("A ray intersecting a plane from above")
{
    const Plane plane;
    const auto intersections = plane.intersect(Ray(point(0, 1, 0), vector(0, -1, 0)));

    REQUIRE(intersections.size() == 1);
    CHECK(intersections[0].t() == 1);
    CHECK(&intersections[0].object() == &plane);
}

SCENARIO("A ray intersecting a plane from below")
{
    const Plane plane;
    const auto intersections = plane.intersect(Ray(point(0, -1, 0), vector(0, 1, 0)));

    REQUIRE(intersections.size() == 1);
    CHECK(intersections[0].t() == 1);
    CHECK(&intersections[0].object() == &plane);
}

SCENARIO("A finite plane rejects rays outside its local bounds")
{
    const Plane plane(0.5, 0.5);

    CHECK(plane.intersect(Ray(point(0, 1, 0), vector(0, -1, 0))).size() == 1);
    CHECK(plane.intersect(Ray(point(0.6, 1, 0), vector(0, -1, 0))).empty());
}
