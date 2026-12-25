#include "ShadowWorld.h"
#include "../Chapter4.Transformations/Transformations.h"

#include <catch_amalgamated.hpp>
#include <cmath>
#include <numbers>

using namespace raytracer;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr double tolerance = 1e-4;

void closeColor(const Color& actual, const Color& expected)
{
    CHECK_THAT(actual.red(), WithinAbs(expected.red(), tolerance));
    CHECK_THAT(actual.green(), WithinAbs(expected.green(), tolerance));
    CHECK_THAT(actual.blue(), WithinAbs(expected.blue(), tolerance));
}

HitComputations makeComps(const Intersections& intersections, std::size_t index, const Ray& ray)
{
    return HitComputations(intersections, index, ray);
}
}

SCENARIO("There is no shadow when nothing is collinear with point and light")
{
    ShadowWorld world(defaultWorld());
    CHECK_FALSE(world.isShadowed(point(0, 10, 0)));
}

SCENARIO("The shadow when an object is between the point and the light")
{
    ShadowWorld world(defaultWorld());
    CHECK(world.isShadowed(point(10, -10, 10)));
}

SCENARIO("There is no shadow when an object is behind the light")
{
    ShadowWorld world(defaultWorld());
    CHECK_FALSE(world.isShadowed(point(-20, 20, -20)));
}

SCENARIO("There is no shadow when an object is behind the point")
{
    ShadowWorld world(defaultWorld());
    CHECK_FALSE(world.isShadowed(point(-2, 2, -2)));
}

SCENARIO("shade_hit() is given an intersection in shadow")
{
    ShadowWorld world;
    world.setLight(pointLight(point(0, 0, -10), Color(1, 1, 1)));
    world.addObject(Sphere{});
    Sphere second;
    second.setTransform(translation(0, 0, 10));
    world.addObject(std::move(second));
    const Ray ray(point(0, 0, 5), vector(0, 0, 1));
    const Intersections intersections{{4, *world.objects()[1]}};
    closeColor(world.shadeHit(makeComps(intersections, 0, ray)), Color(0.1, 0.1, 0.1));
}
