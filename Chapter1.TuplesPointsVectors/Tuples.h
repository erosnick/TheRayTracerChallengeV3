#pragma once

#include <cmath>

namespace raytracer
{
namespace detail
{
inline constexpr double pointW = 1.0;
inline constexpr double vectorW = 0.0;
inline constexpr double epsilon = 1e-5;

inline bool nearlyEqual(double a, double b)
{
    return std::abs(a - b) < epsilon;
}
}

class Tuple
{
public:
    constexpr Tuple(double x, double y, double z, double w)
        : x_(x), y_(y), z_(z), w_(w)
    {
    }

    constexpr double x() const { return x_; }
    constexpr double y() const { return y_; }
    constexpr double z() const { return z_; }
    constexpr double w() const { return w_; }

    constexpr bool isPoint() const { return w_ == detail::pointW; }
    constexpr bool isVector() const { return w_ == detail::vectorW; }

    bool operator==(const Tuple& other) const
    {
        return detail::nearlyEqual(x_, other.x_) && detail::nearlyEqual(y_, other.y_)
            && detail::nearlyEqual(z_, other.z_) && detail::nearlyEqual(w_, other.w_);
    }

    constexpr Tuple operator+(const Tuple& other) const
    {
        return {x_ + other.x_, y_ + other.y_, z_ + other.z_, w_ + other.w_};
    }

    constexpr Tuple operator-(const Tuple& other) const
    {
        return {x_ - other.x_, y_ - other.y_, z_ - other.z_, w_ - other.w_};
    }

    constexpr Tuple operator-() const
    {
        return {-x_, -y_, -z_, -w_};
    }

    constexpr Tuple operator*(double scalar) const
    {
        return {x_ * scalar, y_ * scalar, z_ * scalar, w_ * scalar};
    }

    constexpr Tuple operator/(double scalar) const
    {
        return {x_ / scalar, y_ / scalar, z_ / scalar, w_ / scalar};
    }

private:
    double x_;
    double y_;
    double z_;
    double w_;
};

constexpr Tuple point(double x, double y, double z)
{
    return {x, y, z, detail::pointW};
}

constexpr Tuple vector(double x, double y, double z)
{
    return {x, y, z, detail::vectorW};
}

constexpr double dot(const Tuple& a, const Tuple& b)
{
    return a.x() * b.x() + a.y() * b.y() + a.z() * b.z() + a.w() * b.w();
}

inline double magnitude(const Tuple& value)
{
    return std::sqrt(dot(value, value));
}

inline Tuple normalize(const Tuple& value)
{
    return value / magnitude(value);
}

constexpr Tuple cross(const Tuple& a, const Tuple& b)
{
    return vector(a.y() * b.z() - a.z() * b.y(),
                  a.z() * b.x() - a.x() * b.z(),
                  a.x() * b.y() - a.y() * b.x());
}

constexpr Tuple reflect(const Tuple& incident, const Tuple& unitNormal)
{
    // Reverse the component along the surface normal.
    return incident - unitNormal * (2.0 * dot(incident, unitNormal));
}

class Color
{
public:
    constexpr Color(double red, double green, double blue)
        : red_(red), green_(green), blue_(blue)
    {
    }

    constexpr double red() const { return red_; }
    constexpr double green() const { return green_; }
    constexpr double blue() const { return blue_; }

    bool operator==(const Color& other) const
    {
        return detail::nearlyEqual(red_, other.red_) && detail::nearlyEqual(green_, other.green_)
            && detail::nearlyEqual(blue_, other.blue_);
    }

    constexpr Color operator+(const Color& other) const
    {
        return {red_ + other.red_, green_ + other.green_, blue_ + other.blue_};
    }

    constexpr Color operator-(const Color& other) const
    {
        return {red_ - other.red_, green_ - other.green_, blue_ - other.blue_};
    }

    constexpr Color operator*(double scalar) const
    {
        return {red_ * scalar, green_ * scalar, blue_ * scalar};
    }

    constexpr Color operator*(const Color& other) const
    {
        return {red_ * other.red_, green_ * other.green_, blue_ * other.blue_};
    }

private:
    double red_;
    double green_;
    double blue_;
};
}
