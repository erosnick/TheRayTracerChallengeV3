#include "Tuples.h"

#include <catch_amalgamated.hpp>
#include <cmath>

using namespace raytracer;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr double tolerance = 1e-5;
}

SCENARIO("A tuple with w=1.0 is a point")
{
    const Tuple a(4.3, -4.2, 3.1, 1.0);

    CHECK(a.x() == 4.3);
    CHECK(a.y() == -4.2);
    CHECK(a.z() == 3.1);
    CHECK(a.w() == 1.0);
    CHECK(a.isPoint());
    CHECK_FALSE(a.isVector());
}

SCENARIO("A tuple with w=0 is a vector")
{
    const Tuple a(4.3, -4.2, 3.1, 0.0);

    CHECK(a.x() == 4.3);
    CHECK(a.y() == -4.2);
    CHECK(a.z() == 3.1);
    CHECK(a.w() == 0.0);
    CHECK_FALSE(a.isPoint());
    CHECK(a.isVector());
}

SCENARIO("point() creates tuples with w=1")
{
    CHECK(point(4, -4, 3) == Tuple(4, -4, 3, 1));
}

SCENARIO("vector() creates tuples with w=0")
{
    CHECK(vector(4, -4, 3) == Tuple(4, -4, 3, 0));
}

SCENARIO("Adding two tuples")
{
    const Tuple a(3, -2, 5, 1);
    const Tuple b(-2, 3, 1, 0);

    CHECK(a + b == Tuple(1, 1, 6, 1));
}

SCENARIO("Subtracting two points")
{
    CHECK(point(3, 2, 1) - point(5, 6, 7) == vector(-2, -4, -6));
}

SCENARIO("Subtracting a vector from a point")
{
    CHECK(point(3, 2, 1) - vector(5, 6, 7) == point(-2, -4, -6));
}

SCENARIO("Subtracting two vectors")
{
    CHECK(vector(3, 2, 1) - vector(5, 6, 7) == vector(-2, -4, -6));
}

SCENARIO("Subtracting a vector from the zero vector")
{
    CHECK(vector(0, 0, 0) - vector(1, -2, 3) == vector(-1, 2, -3));
}

SCENARIO("Negating a tuple")
{
    const Tuple a(1, -2, 3, -4);

    CHECK(-a == Tuple(-1, 2, -3, 4));
}

SCENARIO("Multiplying a tuple by a scalar")
{
    const Tuple a(1, -2, 3, -4);

    CHECK(a * 3.5 == Tuple(3.5, -7, 10.5, -14));
}

SCENARIO("Multiplying a tuple by a fraction")
{
    const Tuple a(1, -2, 3, -4);

    CHECK(a * 0.5 == Tuple(0.5, -1, 1.5, -2));
}

SCENARIO("Dividing a tuple by a scalar")
{
    const Tuple a(1, -2, 3, -4);

    CHECK(a / 2 == Tuple(0.5, -1, 1.5, -2));
}

SCENARIO("Computing the magnitude of vector(1, 0, 0)")
{
    CHECK(magnitude(vector(1, 0, 0)) == 1.0);
}

SCENARIO("Computing the magnitude of vector(0, 1, 0)")
{
    CHECK(magnitude(vector(0, 1, 0)) == 1.0);
}

SCENARIO("Computing the magnitude of vector(0, 0, 1)")
{
    CHECK(magnitude(vector(0, 0, 1)) == 1.0);
}

SCENARIO("Computing the magnitude of vector(1, 2, 3)")
{
    CHECK_THAT(magnitude(vector(1, 2, 3)), WithinAbs(std::sqrt(14.0), tolerance));
}

SCENARIO("Computing the magnitude of vector(-1, -2, -3)")
{
    CHECK_THAT(magnitude(vector(-1, -2, -3)), WithinAbs(std::sqrt(14.0), tolerance));
}

SCENARIO("Normalizing vector(4, 0, 0) gives (1, 0, 0)")
{
    CHECK(normalize(vector(4, 0, 0)) == vector(1, 0, 0));
}

SCENARIO("Normalizing vector(1, 2, 3)")
{
    CHECK(normalize(vector(1, 2, 3)) == vector(0.26726, 0.53452, 0.80178));
}

SCENARIO("The magnitude of a normalized vector")
{
    const Tuple norm = normalize(vector(1, 2, 3));

    CHECK_THAT(magnitude(norm), WithinAbs(1.0, tolerance));
}

SCENARIO("The dot product of two tuples")
{
    CHECK(dot(vector(1, 2, 3), vector(2, 3, 4)) == 20.0);
}

SCENARIO("The cross product of two vectors")
{
    const Tuple a = vector(1, 2, 3);
    const Tuple b = vector(2, 3, 4);

    CHECK(cross(a, b) == vector(-1, 2, -1));
    CHECK(cross(b, a) == vector(1, -2, 1));
}

SCENARIO("Colors are (red, green, blue) tuples")
{
    const Color c(-0.5, 0.4, 1.7);

    CHECK(c.red() == -0.5);
    CHECK(c.green() == 0.4);
    CHECK(c.blue() == 1.7);
}

SCENARIO("Adding colors")
{
    const Color a(0.9, 0.6, 0.75);
    const Color b(0.7, 0.1, 0.25);

    CHECK(a + b == Color(1.6, 0.7, 1.0));
}

SCENARIO("Subtracting colors")
{
    const Color a(0.9, 0.6, 0.75);
    const Color b(0.7, 0.1, 0.25);

    CHECK(a - b == Color(0.2, 0.5, 0.5));
}

SCENARIO("Multiplying a color by a scalar")
{
    CHECK(Color(0.2, 0.3, 0.4) * 2 == Color(0.4, 0.6, 0.8));
}

SCENARIO("Multiplying colors")
{
    const Color a(1, 0.2, 0.4);
    const Color b(0.9, 1, 0.1);

    CHECK(a * b == Color(0.9, 0.2, 0.04));
}

SCENARIO("Reflecting a vector approaching at 45°")
{
    const Tuple v = vector(1, -1, 0);
    const Tuple n = vector(0, 1, 0);

    CHECK(reflect(v, n) == vector(1, 1, 0));
}

SCENARIO("Reflecting a vector off a slanted surface")
{
    const Tuple v = vector(0, -1, 0);
    const double component = std::sqrt(2.0) / 2.0;
    const Tuple n = vector(component, component, 0);

    CHECK(reflect(v, n) == vector(1, 0, 0));
}
