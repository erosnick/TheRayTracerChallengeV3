#pragma once

#include "../Chapter1.TuplesPointsVectors/Tuples.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <stdexcept>

namespace raytracer
{
template<std::size_t Size>
class Matrix
{
    static_assert(Size > 0);

public:
    constexpr Matrix() = default;

    constexpr explicit Matrix(const double (&rows)[Size][Size])
    {
        for (std::size_t row = 0; row < Size; ++row)
        {
            std::copy_n(rows[row], Size, cells_[row].begin());
        }
    }

    constexpr double operator()(std::size_t row, std::size_t col) const
    {
        return cells_.at(row).at(col);
    }

    bool operator==(const Matrix& other) const
    {
        for (std::size_t row = 0; row < Size; ++row)
        {
            if (!std::equal(cells_[row].begin(), cells_[row].end(),
                            other.cells_[row].begin(), detail::nearlyEqual))
            {
                return false;
            }
        }

        return true;
    }

    constexpr Matrix operator*(const Matrix& other) const
    {
        Matrix result;

        for (std::size_t row = 0; row < Size; ++row)
        {
            for (std::size_t col = 0; col < Size; ++col)
            {
                for (std::size_t i = 0; i < Size; ++i)
                {
                    result.cells_[row][col] += cells_[row][i] * other.cells_[i][col];
                }
            }
        }

        return result;
    }

    static constexpr Matrix identity()
    {
        Matrix result;

        for (std::size_t i = 0; i < Size; ++i)
        {
            result.cells_[i][i] = 1.0;
        }

        return result;
    }

    constexpr Matrix transposed() const
    {
        Matrix result;

        for (std::size_t row = 0; row < Size; ++row)
        {
            for (std::size_t col = 0; col < Size; ++col)
            {
                result.cells_[col][row] = cells_[row][col];
            }
        }

        return result;
    }

    constexpr auto submatrix(std::size_t row, std::size_t col) const requires (Size > 1)
    {
        if (row >= Size || col >= Size)
        {
            throw std::out_of_range("Submatrix index lies outside the matrix");
        }

        double rows[Size - 1][Size - 1]{};

        // Skip the removed row and column while copying.
        for (std::size_t r = 0; r < Size - 1; ++r)
        {
            const std::size_t sourceRow = r < row ? r : r + 1;

            for (std::size_t c = 0; c < Size - 1; ++c)
            {
                const std::size_t sourceCol = c < col ? c : c + 1;
                rows[r][c] = cells_[sourceRow][sourceCol];
            }
        }

        return Matrix<Size - 1>(rows);
    }

    constexpr double minor(std::size_t row, std::size_t col) const requires (Size > 1)
    {
        return submatrix(row, col).determinant();
    }

    constexpr double cofactor(std::size_t row, std::size_t col) const requires (Size > 1)
    {
        const double value = minor(row, col);
        return (row + col) % 2 == 0 ? value : -value;
    }

    constexpr double determinant() const
    {
        if constexpr (Size == 1)
        {
            return cells_[0][0];
        }
        else if constexpr (Size == 2)
        {
            return cells_[0][0] * cells_[1][1] - cells_[0][1] * cells_[1][0];
        }
        else
        {
            // Expand along the first row.
            double result = 0.0;

            for (std::size_t col = 0; col < Size; ++col)
            {
                result += cells_[0][col] * cofactor(0, col);
            }

            return result;
        }
    }

    constexpr bool isInvertible() const
    {
        return determinant() != 0.0;
    }

    constexpr Matrix inverse() const requires (Size > 1)
    {
        const double det = determinant();

        if (det == 0.0)
        {
            throw std::domain_error("Singular matrix has no inverse");
        }

        Matrix result;

        // Transpose the cofactors to form the adjugate.
        for (std::size_t row = 0; row < Size; ++row)
        {
            for (std::size_t col = 0; col < Size; ++col)
            {
                result.cells_[col][row] = cofactor(row, col) / det;
            }
        }

        return result;
    }

private:
    std::array<std::array<double, Size>, Size> cells_{};
};

constexpr Tuple operator*(const Matrix<4>& matrix, const Tuple& tuple)
{
    const auto component = [&](std::size_t row)
    {
        return dot(Tuple(matrix(row, 0), matrix(row, 1), matrix(row, 2), matrix(row, 3)), tuple);
    };

    return {component(0), component(1), component(2), component(3)};
}
}
