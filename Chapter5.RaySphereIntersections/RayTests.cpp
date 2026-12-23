#include "Ray.h"
#include "../Chapter4.Transformations/Transformations.h"

#include <catch_amalgamated.hpp>

using namespace raytracer;

SCENARIO("Creating and querying a ray")
{
    const Tuple origin = point(1, 2, 3);
    const Tuple direction = vector(4, 5, 6);
    const Ray ray(origin, direction);

    CHECK(ray.origin() == origin);
    CHECK(ray.direction() == direction);
}

SCENARIO("Computing a point from a distance")
{
    const Ray ray(point(2, 3, 4), vector(1, 0, 0));

    CHECK(ray.position(0) == point(2, 3, 4));
    CHECK(ray.position(1) == point(3, 3, 4));
    CHECK(ray.position(-1) == point(1, 3, 4));
    CHECK(ray.position(2.5) == point(4.5, 3, 4));
}

SCENARIO("Translating a ray")
{
    const Ray ray(point(1, 2, 3), vector(0, 1, 0));
    const Ray translated = ray.transformed(translation(3, 4, 5));

    CHECK(translated.origin() == point(4, 6, 8));
    CHECK(translated.direction() == ray.direction());
}

SCENARIO("Scaling a ray")
{
    const Ray ray(point(1, 2, 3), vector(0, 1, 0));
    const Ray scaled = ray.transformed(scaling(2, 3, 4));

    CHECK(scaled.origin() == point(2, 6, 12));
    CHECK(scaled.direction() == vector(0, 3, 0));
}
