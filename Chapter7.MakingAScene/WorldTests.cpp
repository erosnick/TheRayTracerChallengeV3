#include "World.h"
#include "../Chapter4.Transformations/Transformations.h"

#include <catch_amalgamated.hpp>
#include <cmath>
#include <numbers>

using namespace raytracer;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr double tolerance = 1e-4;
constexpr double diagonal = std::numbers::sqrt2 / 2.0;

HitComputations makeComps(std::initializer_list<Intersection> values, std::size_t index, const Ray& ray)
{
    const Intersections intersections(values);
    return HitComputations(intersections, index, ray);
}

void closeColor(const Color& actual, const Color& expected)
{
    CHECK_THAT(actual.red(), WithinAbs(expected.red(), tolerance));
    CHECK_THAT(actual.green(), WithinAbs(expected.green(), tolerance));
    CHECK_THAT(actual.blue(), WithinAbs(expected.blue(), tolerance));
}

Shape& object(World& world, std::size_t index)
{
    return *world.objects().at(index);
}

void setMaterial(Shape& shape, const std::function<void(Material&)>& edit)
{
    Material material = shape.material();
    edit(material);
    shape.setMaterial(material);
}
}

SCENARIO("Creating a world")
{
    const World world;
    CHECK(world.objects().empty());
    CHECK_FALSE(world.light().has_value());
}

SCENARIO("The default world")
{
    const World world = defaultWorld();
    REQUIRE(world.light().has_value());
    CHECK(world.light()->position() == point(-10, 10, -10));
    CHECK(world.light()->intensity() == Color(1, 1, 1));
    REQUIRE(world.objects().size() == 2);
    CHECK(object(const_cast<World&>(world), 0).material().color() == Color(0.8, 1, 0.6));
    CHECK(object(const_cast<World&>(world), 0).material().diffuse() == 0.7);
    CHECK(object(const_cast<World&>(world), 0).material().specular() == 0.2);
    CHECK(object(const_cast<World&>(world), 1).transform() == scaling(0.5, 0.5, 0.5));
}

SCENARIO("Intersect a world with a ray")
{
    const auto xs = defaultWorld().intersect(Ray(point(0, 0, -5), vector(0, 0, 1)));
    REQUIRE(xs.size() == 4);
    CHECK(xs[0].t() == 4);
    CHECK(xs[1].t() == 4.5);
    CHECK(xs[2].t() == 5.5);
    CHECK(xs[3].t() == 6);
}

SCENARIO("Shading an intersection")
{
    const World world = defaultWorld();
    const Ray ray(point(0, 0, -5), vector(0, 0, 1));
    closeColor(world.shadeHit(makeComps({{4, *world.objects()[0]}}, 0, ray)),
               Color(0.38066, 0.47583, 0.2855));
}

SCENARIO("Shading an intersection from the inside")
{
    World world = defaultWorld();
    world.setLight(pointLight(point(0, 0.25, 0), Color(1, 1, 1)));
    const Ray ray(point(0, 0, 0), vector(0, 0, 1));
    closeColor(world.shadeHit(makeComps({{0.5, *world.objects()[1]}}, 0, ray)),
               Color(0.90498, 0.90498, 0.90498));
}

SCENARIO("The color when a ray misses")
{
    closeColor(defaultWorld().colorAt(Ray(point(0, 0, -5), vector(0, 1, 0))), Color(0, 0, 0));
}

SCENARIO("The color when a ray hits")
{
    closeColor(defaultWorld().colorAt(Ray(point(0, 0, -5), vector(0, 0, 1))),
               Color(0.38066, 0.47583, 0.2855));
}

SCENARIO("The color with an intersection behind the ray")
{
    World world = defaultWorld();
    setMaterial(object(world, 0), [](Material& m) { m.setAmbient(1); });
    setMaterial(object(world, 1), [](Material& m) { m.setAmbient(1); });
    closeColor(world.colorAt(Ray(point(0, 0, 0.75), vector(0, 0, -1))),
               object(world, 1).material().color());
}

SCENARIO("There is no shadow when nothing is collinear with point and light")
{
    CHECK_FALSE(defaultWorld().isShadowed(point(0, 10, 0)));
}

SCENARIO("The shadow when an object is between the point and the light")
{
    CHECK(defaultWorld().isShadowed(point(10, -10, 10)));
}

SCENARIO("There is no shadow when an object is behind the light")
{
    CHECK_FALSE(defaultWorld().isShadowed(point(-20, 20, -20)));
}

SCENARIO("There is no shadow when an object is behind the point")
{
    CHECK_FALSE(defaultWorld().isShadowed(point(-2, 2, -2)));
}

SCENARIO("shade_hit() is given an intersection in shadow")
{
    World world;
    world.setLight(pointLight(point(0, 0, -10), Color(1, 1, 1)));
    world.addObject(Sphere{});
    Sphere second;
    second.setTransform(translation(0, 0, 10));
    world.addObject(std::move(second));
    closeColor(world.shadeHit(makeComps({{4, *world.objects()[1]}}, 0,
                                               Ray(point(0, 0, 5), vector(0, 0, 1)))),
               Color(0.1, 0.1, 0.1));
}

SCENARIO("The reflected color for a nonreflective material")
{
    World world = defaultWorld();
    setMaterial(object(world, 1), [](Material& m) { m.setAmbient(1); });
    closeColor(world.reflectedColor(makeComps({{1, object(world, 1)}}, 0,
                                                    Ray(point(0, 0, 0), vector(0, 0, 1)))),
               Color(0, 0, 0));
}

SCENARIO("The reflected color for a reflective material")
{
    World world = defaultWorld();
    Plane plane;
    setMaterial(plane, [](Material& m) { m.setReflective(0.5); });
    plane.setTransform(translation(0, -1, 0));
    world.addObject(std::move(plane));
    closeColor(world.reflectedColor(makeComps({{std::numbers::sqrt2, *world.objects().back()}}, 0,
                                                    Ray(point(0, 0, -3), vector(0, -diagonal, diagonal)))),
               Color(0.19032, 0.2379, 0.14274));
}

SCENARIO("shade_hit() with a reflective material")
{
    World world = defaultWorld();
    Plane plane;
    setMaterial(plane, [](Material& m) { m.setReflective(0.5); });
    plane.setTransform(translation(0, -1, 0));
    world.addObject(std::move(plane));
    closeColor(world.shadeHit(makeComps({{std::numbers::sqrt2, *world.objects().back()}}, 0,
                                              Ray(point(0, 0, -3), vector(0, -diagonal, diagonal)))),
               Color(0.87677, 0.92436, 0.82918));
}

SCENARIO("color_at() with mutually reflective surfaces")
{
    World world;
    world.setLight(pointLight(point(0, 0, 0), Color(1, 1, 1)));
    Plane lower;
    setMaterial(lower, [](Material& m) { m.setReflective(1); });
    lower.setTransform(translation(0, -1, 0));
    world.addObject(std::move(lower));
    Plane upper;
    setMaterial(upper, [](Material& m) { m.setReflective(1); });
    upper.setTransform(translation(0, 1, 0));
    world.addObject(std::move(upper));
    CHECK_NOTHROW(world.colorAt(Ray(point(0, 0, 0), vector(0, 1, 0))));
}

SCENARIO("The reflected color at the maximum recursive depth")
{
    World world = defaultWorld();
    Plane plane;
    setMaterial(plane, [](Material& m) { m.setReflective(0.5); });
    plane.setTransform(translation(0, -1, 0));
    world.addObject(std::move(plane));
    closeColor(world.reflectedColor(makeComps({{std::numbers::sqrt2, *world.objects().back()}}, 0,
                                                    Ray(point(0, 0, -3), vector(0, -diagonal, diagonal))), 0),
               Color(0, 0, 0));
}

SCENARIO("The refracted color with an opaque surface")
{
    const World world = defaultWorld();
    const Intersections xs{{4, *world.objects()[0]}, {6, *world.objects()[0]}};
    closeColor(world.refractedColor(HitComputations(xs, 0, Ray(point(0, 0, -5), vector(0, 0, 1))), 5),
               Color(0, 0, 0));
}

SCENARIO("The refracted color at the maximum recursive depth")
{
    World world = defaultWorld();
    setMaterial(object(world, 0), [](Material& m) { m.setTransparency(1); m.setRefractiveIndex(1.5); });
    const Intersections xs{{4, object(world, 0)}, {6, object(world, 0)}};
    closeColor(world.refractedColor(HitComputations(xs, 0, Ray(point(0, 0, -5), vector(0, 0, 1))), 0),
               Color(0, 0, 0));
}

SCENARIO("The refracted color under total internal reflection")
{
    World world = defaultWorld();
    setMaterial(object(world, 0), [](Material& m) { m.setTransparency(1); m.setRefractiveIndex(1.5); });
    const Intersections xs{{-diagonal, object(world, 0)}, {diagonal, object(world, 0)}};
    closeColor(world.refractedColor(HitComputations(xs, 1, Ray(point(0, 0, diagonal), vector(0, 1, 0))), 5),
               Color(0, 0, 0));
}

SCENARIO("The refracted color with a refracted ray")
{
    World world = defaultWorld();
    setMaterial(object(world, 0), [](Material& m)
    {
        m.setAmbient(1);
        m.setPattern([](const Tuple& p) { return Color(p.x(), p.y(), p.z()); });
    });
    setMaterial(object(world, 1), [](Material& m) { m.setTransparency(1); m.setRefractiveIndex(1.5); });
    const Intersections xs{{-0.9899, object(world, 0)}, {-0.4899, object(world, 1)},
                           {0.4899, object(world, 1)}, {0.9899, object(world, 0)}};
    closeColor(world.refractedColor(HitComputations(xs, 2, Ray(point(0, 0, 0.1), vector(0, 1, 0))), 5),
               Color(0, 0.99888, 0.04725));
}

SCENARIO("shade_hit() with a transparent material")
{
    World world = defaultWorld();
    Plane floor;
    setMaterial(floor, [](Material& m) { m.setTransparency(0.5); m.setRefractiveIndex(1.5); });
    floor.setTransform(translation(0, -1, 0));
    world.addObject(std::move(floor));
    Sphere ball;
    setMaterial(ball, [](Material& m) { m.setColor(Color(1, 0, 0)); m.setAmbient(0.5); });
    ball.setTransform(translation(0, -3.5, -0.5));
    world.addObject(std::move(ball));
    const Intersections xs{{std::numbers::sqrt2, *world.objects()[2]}};
    closeColor(world.shadeHit(HitComputations(xs, 0, Ray(point(0, 0, -3), vector(0, -diagonal, diagonal))), 5),
               Color(0.93642, 0.68642, 0.68642));
}

SCENARIO("shade_hit() with a reflective, transparent material")
{
    World world = defaultWorld();
    Plane floor;
    setMaterial(floor, [](Material& m)
    {
        m.setReflective(0.5); m.setTransparency(0.5); m.setRefractiveIndex(1.5);
    });
    floor.setTransform(translation(0, -1, 0));
    world.addObject(std::move(floor));
    Sphere ball;
    setMaterial(ball, [](Material& m) { m.setColor(Color(1, 0, 0)); m.setAmbient(0.5); });
    ball.setTransform(translation(0, -3.5, -0.5));
    world.addObject(std::move(ball));
    const Intersections xs{{std::numbers::sqrt2, *world.objects()[2]}};
    closeColor(world.shadeHit(HitComputations(xs, 0, Ray(point(0, 0, -3), vector(0, -diagonal, diagonal))), 5),
               Color(0.93391, 0.69643, 0.69243));
}
