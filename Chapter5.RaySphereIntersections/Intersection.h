#pragma once

#include "../Chapter1.TuplesPointsVectors/Tuples.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace raytracer
{
class Ray;
class Shape;
class Triangle;
class MeshMedium;

namespace detail
{
inline constexpr double airIndex = 1.0;
}

// Intersections borrow their shapes, which must outlive them.
class Intersection
{
    friend class HitComputations;
    friend class Triangle;

public:
    Intersection(double t, std::reference_wrapper<const Shape> object, double u = 0.0, double v = 0.0)
        : t_(t), object_(object), u_(u), v_(v)
    {
    }

    double t() const { return t_; }
    const Shape& object() const { return object_.get(); }
    double u() const { return u_; }
    double v() const { return v_; }

    bool operator==(const Intersection& other) const
    {
        return t_ == other.t_ && &object() == &other.object() && u_ == other.u_ && v_ == other.v_;
    }

private:
    double t_;
    std::reference_wrapper<const Shape> object_;
    double u_;
    double v_;
    const MeshMedium* medium_ = nullptr;
    bool entering_ = false;
};

using Intersections = std::vector<Intersection>;

std::optional<Intersection> hit(std::span<const Intersection> intersections);

class HitComputations
{
public:
    HitComputations(const Intersection& intersection, const Ray& ray);

    // Refraction needs the full sequence, ordered by t, including negative hits.
    HitComputations(std::span<const Intersection> intersections, std::size_t index, const Ray& ray);

    double t() const { return intersection_.t(); }
    const Shape& object() const { return intersection_.object(); }
    const Tuple& point() const { return point_; }
    const Tuple& eye() const { return eye_; }
    const Tuple& normal() const { return normal_; }
    bool inside() const { return inside_; }
    double n1() const { return n1_; }
    double n2() const { return n2_; }

    Tuple overPoint() const;
    Tuple underPoint() const;
    Tuple reflection() const;
    double schlick() const;

private:
    Intersection intersection_;
    Tuple point_;
    Tuple eye_;
    Tuple normal_;
    bool inside_;
    double n1_ = detail::airIndex;
    double n2_ = detail::airIndex;
};
}
