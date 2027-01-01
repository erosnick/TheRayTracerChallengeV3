#include "Shapes.h"
#include "../Chapter4.Transformations/Transformations.h"

#include <catch_amalgamated.hpp>
#include <array>
#include <numbers>

using namespace raytracer;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr double diagonal = std::numbers::sqrt2 / 2.0;
constexpr double tolerance = 1e-5;
constexpr double offsetThreshold = detail::epsilon / 2.0;
constexpr Ray rayFromFront(point(0, 0, -5), vector(0, 0, 1));
constexpr Ray rayFromCenter(point(0, 0, 0), vector(0, 0, 1));
constexpr auto behindSurface = translation(0, 0, 1);

Sphere glassWithIndex(const Matrix<4>& transform, double index)
{
    Sphere sphere = glassSphere();
    sphere.setTransform(transform);
    Material material = sphere.material();
    material.setRefractiveIndex(index);
    sphere.setMaterial(material);

    return sphere;
}
}

SCENARIO("An intersection encapsulates t and object")
{
    const Sphere sphere;
    const Intersection i(3.5, sphere);

    CHECK(i.t() == 3.5);
    CHECK(&i.object() == &sphere);
}

SCENARIO("Precomputing the state of an intersection")
{
    const Sphere sphere;
    const Intersection i(4, sphere);
    const HitComputations comps(i, rayFromFront);

    CHECK(comps.t() == i.t());
    CHECK(&comps.object() == &i.object());
    CHECK(comps.point() == point(0, 0, -1));
    CHECK(comps.eye() == vector(0, 0, -1));
    CHECK(comps.normal() == vector(0, 0, -1));
}

SCENARIO("Precomputing the reflection vector")
{
    const Plane plane;
    const Ray ray(point(0, 1, -1), vector(0, -diagonal, diagonal));
    const Intersection i(std::numbers::sqrt2, plane);
    const HitComputations comps(i, ray);

    CHECK(comps.reflection() == vector(0, diagonal, diagonal));
}

SCENARIO("The hit, when an intersection occurs on the outside")
{
    const Sphere sphere;
    const Intersection i(4, sphere);
    const HitComputations comps(i, rayFromFront);

    CHECK_FALSE(comps.inside());
}

SCENARIO("The hit, when an intersection occurs on the inside")
{
    const Sphere sphere;
    const Intersection i(1, sphere);
    const HitComputations comps(i, rayFromCenter);

    CHECK(comps.point() == point(0, 0, 1));
    CHECK(comps.eye() == vector(0, 0, -1));
    CHECK(comps.inside());
    CHECK(comps.normal() == vector(0, 0, -1));
}

SCENARIO("The hit should offset the point")
{
    Sphere sphere;
    sphere.setTransform(behindSurface);
    const Intersection i(5, sphere);
    const HitComputations comps(i, rayFromFront);

    CHECK(comps.overPoint().z() < -offsetThreshold);
    CHECK(comps.point().z() > comps.overPoint().z());
}

SCENARIO("The under point is offset below the surface")
{
    Sphere sphere = glassSphere();
    sphere.setTransform(behindSurface);
    const Intersections xs{{5, sphere}};
    const HitComputations comps(xs, 0, rayFromFront);

    CHECK(comps.underPoint().z() > offsetThreshold);
    CHECK(comps.point().z() < comps.underPoint().z());
}

SCENARIO("Aggregating intersections")
{
    const Sphere sphere;
    const Intersection i1(1, sphere);
    const Intersection i2(2, sphere);
    const Intersections xs{i1, i2};

    REQUIRE(xs.size() == 2);
    CHECK(xs[0].t() == 1);
    CHECK(xs[1].t() == 2);
}

SCENARIO("The hit, when all intersections have positive t")
{
    const Sphere sphere;
    const Intersection i1(1, sphere);
    const Intersection i2(2, sphere);
    const Intersections xs{i2, i1};

    CHECK(hit(xs) == i1);
}

SCENARIO("The hit, when some intersections have negative t")
{
    const Sphere sphere;
    const Intersection i1(-1, sphere);
    const Intersection i2(1, sphere);
    const Intersections xs{i2, i1};

    CHECK(hit(xs) == i2);
}

SCENARIO("The hit, when all intersections have negative t")
{
    const Sphere sphere;
    const Intersection i1(-2, sphere);
    const Intersection i2(-1, sphere);
    const Intersections xs{i2, i1};

    CHECK_FALSE(hit(xs).has_value());
}

SCENARIO("The hit is always the lowest nonnegative intersection")
{
    const Sphere sphere;
    const Intersection i4(2, sphere);
    Intersections xs{{5, sphere}, {7, sphere}, {-3, sphere}, i4};

    CHECK(hit(xs) == i4);

    const Intersection atOrigin(0, sphere);
    xs.push_back(atOrigin);
    CHECK(hit(xs) == atOrigin);
}

SCENARIO("Finding n1 and n2 at various intersections")
{
    const Sphere a = glassWithIndex(scaling(2, 2, 2), 1.5);
    const Sphere b = glassWithIndex(translation(0, 0, -0.25), 2.0);
    const Sphere c = glassWithIndex(translation(0, 0, 0.25), 2.5);
    const Ray ray(point(0, 0, -4), vector(0, 0, 1));
    const Intersections xs{{2, a}, {2.75, b}, {3.25, c}, {4.75, b}, {5.25, c}, {6, a}};
    constexpr std::array expected{
        std::array{1.0, 1.5},
        std::array{1.5, 2.0},
        std::array{2.0, 2.5},
        std::array{2.5, 2.5},
        std::array{2.5, 1.5},
        std::array{1.5, 1.0}
    };

    for (std::size_t index = 0; index < expected.size(); ++index)
    {
        CAPTURE(index);
        const HitComputations comps(xs, index, ray);

        CHECK(comps.n1() == expected[index][0]);
        CHECK(comps.n2() == expected[index][1]);
    }
}

SCENARIO("A mesh shares one refractive medium across triangles")
{
    constexpr double glassIor = 1.52;
    const auto medium = std::make_shared<const MeshMedium>();
    Triangle entry(point(-1, -1, -1), point(-1, 1, -1), point(1, 1, -1), medium);
    Triangle adjacent(point(-1, -1, -1), point(1, 1, -1), point(1, -1, -1), medium);
    Triangle exit(point(-1, -1, 1), point(1, -1, 1), point(0, 1, 1), medium);
    Material glass;
    glass.setRefractiveIndex(glassIor);
    entry.setMaterial(glass);
    adjacent.setMaterial(glass);
    exit.setMaterial(glass);

    // 中心射线穿过入口两三角形的公共边。
    for (const auto& ray : {rayFromFront, rayFromCenter})
    {
        const auto a = entry.intersect(ray);
        const auto b = adjacent.intersect(ray);
        const auto c = exit.intersect(ray);
        REQUIRE(a.size() == 1);
        REQUIRE(b.size() == 1);
        REQUIRE(c.size() == 1);
        const Intersections xs{a.front(), b.front(), c.front()};
        for (std::size_t i = 0; i < 2; ++i)
        {
            const HitComputations incoming(xs, i, ray);
            CHECK(incoming.n1() == detail::airIndex);
            CHECK(incoming.n2() == glassIor);
        }

        const HitComputations outgoing(xs, 2, ray);
        CHECK(outgoing.n1() == glassIor);
        CHECK(outgoing.n2() == detail::airIndex);
    }
}

SCENARIO("The Schlick approximation under total internal reflection")
{
    const Sphere sphere = glassSphere();
    const Ray ray(point(0, 0, diagonal), vector(0, 1, 0));
    const Intersections xs{{-diagonal, sphere}, {diagonal, sphere}};
    const HitComputations comps(xs, 1, ray);

    CHECK(comps.schlick() == 1.0);
}

SCENARIO("The Schlick approximation with a perpendicular viewing angle")
{
    const Sphere sphere = glassSphere();
    const Ray ray(point(0, 0, 0), vector(0, 1, 0));
    const Intersections xs{{-1, sphere}, {1, sphere}};
    const HitComputations comps(xs, 1, ray);

    CHECK_THAT(comps.schlick(), WithinAbs(0.04, tolerance));
}

SCENARIO("The Schlick approximation with small angle and n2 > n1")
{
    const Sphere sphere = glassSphere();
    const Ray ray(point(0, 0.99, -2), vector(0, 0, 1));
    const Intersections xs{{1.8589, sphere}};
    const HitComputations comps(xs, 0, ray);

    CHECK_THAT(comps.schlick(), WithinAbs(0.48873, tolerance));
}

SCENARIO("An intersection can encapsulate `u` and `v`")
{
    const Triangle triangle(point(0, 1, 0), point(-1, 0, 0), point(1, 0, 0));
    const Intersection i(3.5, triangle, 0.2, 0.4);

    CHECK(i.u() == 0.2);
    CHECK(i.v() == 0.4);
}
