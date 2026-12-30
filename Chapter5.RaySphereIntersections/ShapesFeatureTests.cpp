#include "Shapes.h"
#include "../Chapter4.Transformations/Transformations.h"

#include <catch_amalgamated.hpp>
#include <numbers>

using namespace raytracer;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr double diagonal = std::numbers::sqrt3 / 3.0;
constexpr double tolerance = 1e-4;
}

SCENARIO("The default transformation")
{
    const TestShape shape;

    CHECK(shape.transform() == Matrix<4>::identity());
}

SCENARIO("Assigning a transformation")
{
    TestShape shape;
    const auto transform = translation(2, 3, 4);

    shape.setTransform(transform);

    CHECK(shape.transform() == transform);
}

SCENARIO("The default material")
{
    const TestShape shape;

    CHECK(shape.material() == Material());
}

SCENARIO("Assigning a material")
{
    TestShape shape;
    Material material;
    material.setAmbient(1);

    shape.setMaterial(material);

    CHECK(shape.material() == material);
}

SCENARIO("Intersecting a scaled shape with a ray")
{
    TestShape shape;
    shape.setTransform(scaling(2, 2, 2));

    shape.intersect(Ray(point(0, 0, -5), vector(0, 0, 1)));

    REQUIRE(shape.savedRay().has_value());
    CHECK(shape.savedRay()->origin() == point(0, 0, -2.5));
    CHECK(shape.savedRay()->direction() == vector(0, 0, 0.5));
}

SCENARIO("Intersecting a translated shape with a ray")
{
    TestShape shape;
    shape.setTransform(translation(5, 0, 0));

    shape.intersect(Ray(point(0, 0, -5), vector(0, 0, 1)));

    REQUIRE(shape.savedRay().has_value());
    CHECK(shape.savedRay()->origin() == point(-5, 0, -5));
    CHECK(shape.savedRay()->direction() == vector(0, 0, 1));
}

SCENARIO("Computing the normal on a translated shape")
{
    TestShape shape;
    shape.setTransform(translation(0, 1, 0));

    CHECK(shape.normalAt(point(0, 1.70711, -0.70711)) == vector(0, 0.70711, -0.70711));
}

SCENARIO("Computing the normal on a transformed shape")
{
    TestShape shape;
    shape.setTransform(scaling(1, 0.5, 1) * rotationZ(std::numbers::pi / 5.0));
    const double component = std::numbers::sqrt2 / 2.0;

    CHECK(shape.normalAt(point(0, component, -component)) == vector(0, 0.97014, -0.24254));
}

SCENARIO("Intersecting a triangle")
{
    const Triangle triangle(point(0, 1, 0), point(-1, 0, 0), point(1, 0, 0));
    const auto intersections = triangle.intersect(Ray(point(0, 0.5, -2), vector(0, 0, 1)));

    REQUIRE(intersections.size() == 1);
    CHECK_THAT(intersections[0].t(), WithinAbs(2.0, tolerance));
}

SCENARIO("Rejecting a ray outside a triangle")
{
    const Triangle triangle(point(0, 1, 0), point(-1, 0, 0), point(1, 0, 0));

    CHECK(triangle.intersect(Ray(point(-2, 0.5, -2), vector(0, 0, 1))).empty());
}

SCENARIO("A shape has a parent attribute")
{
    const TestShape shape;

    CHECK(shape.parent() == nullptr);
}

SCENARIO("Converting a point from world to object space")
{
    Group g1;
    g1.setTransform(rotationY(std::numbers::pi / 2.0));
    Group g2;
    g2.setTransform(scaling(2, 2, 2));
    g1.addChild(g2);
    Sphere sphere;
    sphere.setTransform(translation(5, 0, 0));
    g2.addChild(sphere);

    CHECK(sphere.worldToObject(point(-2, 0, -10)) == point(0, 0, -1));
}

SCENARIO("Converting a normal from object to world space")
{
    Group g1;
    g1.setTransform(rotationY(std::numbers::pi / 2.0));
    Group g2;
    g2.setTransform(scaling(1, 2, 3));
    g1.addChild(g2);
    Sphere sphere;
    sphere.setTransform(translation(5, 0, 0));
    g2.addChild(sphere);

    const Tuple normal = sphere.normalToWorld(vector(diagonal, diagonal, diagonal));
    CHECK_THAT(normal.x(), WithinAbs(0.2857, tolerance));
    CHECK_THAT(normal.y(), WithinAbs(0.4286, tolerance));
    CHECK_THAT(normal.z(), WithinAbs(-0.8571, tolerance));
}

SCENARIO("Finding the normal on a child object")
{
    Group g1;
    g1.setTransform(rotationY(std::numbers::pi / 2.0));
    Group g2;
    g2.setTransform(scaling(1, 2, 3));
    g1.addChild(g2);
    Sphere sphere;
    sphere.setTransform(translation(5, 0, 0));
    g2.addChild(sphere);

    const Tuple normal = sphere.normalAt(point(1.7321, 1.1547, -5.5774));
    CHECK_THAT(normal.x(), WithinAbs(0.2857, tolerance));
    CHECK_THAT(normal.y(), WithinAbs(0.4286, tolerance));
    CHECK_THAT(normal.z(), WithinAbs(-0.8571, tolerance));
}

SCENARIO("Intersecting a cube")
{
    const Cube cube;
    const auto intersections = cube.intersect(Ray(point(5, 0.5, 0), vector(-1, 0, 0)));

    REQUIRE(intersections.size() == 2);
    CHECK_THAT(intersections[0].t(), WithinAbs(4.0, tolerance));
    CHECK_THAT(intersections[1].t(), WithinAbs(6.0, tolerance));
}

SCENARIO("Computing cube normals")
{
    const Cube cube;

    CHECK(cube.normalAt(point(1, 0.5, -0.8)) == vector(1, 0, 0));
    CHECK(cube.normalAt(point(-0.5, 1, 0.2)) == vector(0, 1, 0));
    CHECK(cube.normalAt(point(-0.2, 0.3, -1)) == vector(0, 0, -1));
}
