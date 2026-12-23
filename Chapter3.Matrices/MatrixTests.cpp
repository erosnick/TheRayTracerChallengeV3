#include "Matrix.h"

#include <catch_amalgamated.hpp>

using raytracer::Matrix;
using raytracer::Tuple;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr double tolerance = 1e-5;
constexpr Matrix<4> sampleMatrix({
    {1, 2, 3, 4},
    {5, 6, 7, 8},
    {9, 8, 7, 6},
    {5, 4, 3, 2}
});
}

SCENARIO("Constructing and inspecting a 4x4 matrix")
{
    const Matrix<4> m({
        {1, 2, 3, 4},
        {5.5, 6.5, 7.5, 8.5},
        {9, 10, 11, 12},
        {13.5, 14.5, 15.5, 16.5}
    });

    CHECK(m(0, 0) == 1);
    CHECK(m(0, 3) == 4);
    CHECK(m(1, 0) == 5.5);
    CHECK(m(1, 2) == 7.5);
    CHECK(m(2, 2) == 11);
    CHECK(m(3, 0) == 13.5);
    CHECK(m(3, 2) == 15.5);
}

SCENARIO("A 2x2 matrix ought to be representable")
{
    const Matrix<2> m({
        {-3, 5},
        {1, -2}
    });

    CHECK(m(0, 0) == -3);
    CHECK(m(0, 1) == 5);
    CHECK(m(1, 0) == 1);
    CHECK(m(1, 1) == -2);
}

SCENARIO("A 3x3 matrix ought to be representable")
{
    const Matrix<3> m({
        {-3, 5, 0},
        {1, -2, -7},
        {0, 1, 1}
    });

    CHECK(m(0, 0) == -3);
    CHECK(m(1, 1) == -2);
    CHECK(m(2, 2) == 1);
}

SCENARIO("Matrix equality with identical matrices")
{
    const Matrix<4> b = sampleMatrix;

    CHECK(sampleMatrix == b);
}

SCENARIO("Matrix equality with different matrices")
{
    const Matrix<4> b({
        {2, 3, 4, 5},
        {6, 7, 8, 9},
        {8, 7, 6, 5},
        {4, 3, 2, 1}
    });

    CHECK(sampleMatrix != b);
}

SCENARIO("Multiplying two matrices")
{
    const Matrix<4> b({
        {-2, 1, 2, 3},
        {3, 2, 1, -1},
        {4, 3, 6, 5},
        {1, 2, 7, 8}
    });
    const Matrix<4> expected({
        {20, 22, 50, 48},
        {44, 54, 114, 108},
        {40, 58, 110, 102},
        {16, 26, 46, 42}
    });

    CHECK(sampleMatrix * b == expected);
}

SCENARIO("A matrix multiplied by a tuple")
{
    const Matrix<4> a({
        {1, 2, 3, 4},
        {2, 4, 4, 2},
        {8, 6, 4, 1},
        {0, 0, 0, 1}
    });

    CHECK(a * Tuple(1, 2, 3, 1) == Tuple(18, 24, 33, 1));
}

SCENARIO("Multiplying a matrix by the identity matrix")
{
    const Matrix<4> a({
        {0, 1, 2, 4},
        {1, 2, 4, 8},
        {2, 4, 8, 16},
        {4, 8, 16, 32}
    });

    CHECK(a * Matrix<4>::identity() == a);
}

SCENARIO("Multiplying the identity matrix by a tuple")
{
    const Tuple a(1, 2, 3, 4);

    CHECK(Matrix<4>::identity() * a == a);
}

SCENARIO("Transposing a matrix")
{
    const Matrix<4> a({
        {0, 9, 3, 0},
        {9, 8, 0, 8},
        {1, 8, 5, 3},
        {0, 0, 5, 8}
    });
    const Matrix<4> expected({
        {0, 9, 1, 0},
        {9, 8, 8, 0},
        {3, 0, 5, 5},
        {0, 8, 3, 8}
    });

    CHECK(a.transposed() == expected);
}

SCENARIO("Transposing the identity matrix")
{
    const auto identity = Matrix<4>::identity();

    CHECK(identity.transposed() == identity);
}

SCENARIO("Calculating the determinant of a 2x2 matrix")
{
    const Matrix<2> a({
        {1, 5},
        {-3, 2}
    });

    CHECK(a.determinant() == 17);
}

SCENARIO("A submatrix of a 3x3 matrix is a 2x2 matrix")
{
    const Matrix<3> a({
        {1, 5, 0},
        {-3, 2, 7},
        {0, 6, -3}
    });
    const Matrix<2> expected({
        {-3, 2},
        {0, 6}
    });

    CHECK(a.submatrix(0, 2) == expected);
}

SCENARIO("A submatrix of a 4x4 matrix is a 3x3 matrix")
{
    const Matrix<4> a({
        {-6, 1, 1, 6},
        {-8, 5, 8, 6},
        {-1, 0, 8, 2},
        {-7, 1, -1, 1}
    });
    const Matrix<3> expected({
        {-6, 1, 6},
        {-8, 8, 6},
        {-7, -1, 1}
    });

    CHECK(a.submatrix(2, 1) == expected);
}

SCENARIO("Calculating a minor of a 3x3 matrix")
{
    const Matrix<3> a({
        {3, 5, 0},
        {2, -1, -7},
        {6, -1, 5}
    });
    const auto b = a.submatrix(1, 0);

    CHECK(b.determinant() == 25);
    CHECK(a.minor(1, 0) == 25);
}

SCENARIO("Calculating a cofactor of a 3x3 matrix")
{
    const Matrix<3> a({
        {3, 5, 0},
        {2, -1, -7},
        {6, -1, 5}
    });

    CHECK(a.minor(0, 0) == -12);
    CHECK(a.cofactor(0, 0) == -12);
    CHECK(a.minor(1, 0) == 25);
    CHECK(a.cofactor(1, 0) == -25);
}

SCENARIO("Calculating the determinant of a 3x3 matrix")
{
    const Matrix<3> a({
        {1, 2, 6},
        {-5, 8, -4},
        {2, 6, 4}
    });

    CHECK(a.cofactor(0, 0) == 56);
    CHECK(a.cofactor(0, 1) == 12);
    CHECK(a.cofactor(0, 2) == -46);
    CHECK(a.determinant() == -196);
}

SCENARIO("Calculating the determinant of a 4x4 matrix")
{
    const Matrix<4> a({
        {-2, -8, 3, 5},
        {-3, 1, 7, 3},
        {1, 2, -9, 6},
        {-6, 7, 7, -9}
    });

    CHECK(a.cofactor(0, 0) == 690);
    CHECK(a.cofactor(0, 1) == 447);
    CHECK(a.cofactor(0, 2) == 210);
    CHECK(a.cofactor(0, 3) == 51);
    CHECK(a.determinant() == -4071);
}

SCENARIO("Testing an invertible matrix for invertibility")
{
    const Matrix<4> a({
        {6, 4, 4, 4},
        {5, 5, 7, 6},
        {4, -9, 3, -7},
        {9, 1, 7, -6}
    });

    CHECK(a.determinant() == -2120);
    CHECK(a.isInvertible());
}

SCENARIO("Testing a noninvertible matrix for invertibility")
{
    const Matrix<4> a({
        {-4, 2, -2, -3},
        {9, 6, 2, 6},
        {0, -5, 1, -5},
        {0, 0, 0, 0}
    });

    CHECK(a.determinant() == 0);
    CHECK_FALSE(a.isInvertible());
    CHECK_THROWS_AS(a.inverse(), std::domain_error);
}

SCENARIO("Calculating the inverse of a matrix")
{
    const Matrix<4> a({
        {-5, 2, 6, -8},
        {1, -5, 1, 8},
        {7, 7, -6, -7},
        {1, -3, 7, 4}
    });
    const Matrix<4> expected({
        {0.21805, 0.45113, 0.24060, -0.04511},
        {-0.80827, -1.45677, -0.44361, 0.52068},
        {-0.07895, -0.22368, -0.05263, 0.19737},
        {-0.52256, -0.81391, -0.30075, 0.30639}
    });
    const auto b = a.inverse();

    CHECK(a.determinant() == 532);
    CHECK(a.cofactor(2, 3) == -160);
    CHECK_THAT(b(3, 2), WithinAbs(-160.0 / 532.0, tolerance));
    CHECK(a.cofactor(3, 2) == 105);
    CHECK_THAT(b(2, 3), WithinAbs(105.0 / 532.0, tolerance));
    CHECK(b == expected);
}

SCENARIO("Calculating the inverse of another matrix")
{
    const Matrix<4> a({
        {8, -5, 9, 2},
        {7, 5, 6, 1},
        {-6, 0, 9, 6},
        {-3, 0, -9, -4}
    });
    const Matrix<4> expected({
        {-0.15385, -0.15385, -0.28205, -0.53846},
        {-0.07692, 0.12308, 0.02564, 0.03077},
        {0.35897, 0.35897, 0.43590, 0.92308},
        {-0.69231, -0.69231, -0.76923, -1.92308}
    });

    CHECK(a.inverse() == expected);
}

SCENARIO("Calculating the inverse of a third matrix")
{
    const Matrix<4> a({
        {9, 3, 0, 9},
        {-5, -2, -6, -3},
        {-4, 9, 6, 4},
        {-7, 6, 6, 2}
    });
    const Matrix<4> expected({
        {-0.04074, -0.07778, 0.14444, -0.22222},
        {-0.07778, 0.03333, 0.36667, -0.33333},
        {-0.02901, -0.14630, -0.10926, 0.12963},
        {0.17778, 0.06667, -0.26667, 0.33333}
    });

    CHECK(a.inverse() == expected);
}

SCENARIO("Multiplying a product by its inverse")
{
    const Matrix<4> a({
        {3, -9, 7, 3},
        {3, -8, 2, -9},
        {-4, 4, 4, 1},
        {-6, 5, -1, 1}
    });
    const Matrix<4> b({
        {8, 2, 2, 2},
        {3, -1, 7, 0},
        {7, 0, 5, 4},
        {6, -2, 0, 5}
    });
    const auto c = a * b;

    CHECK(c * b.inverse() == a);
}
