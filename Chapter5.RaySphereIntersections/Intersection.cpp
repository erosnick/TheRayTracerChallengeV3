#include "Intersection.h"
#include "Shapes.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace raytracer
{
namespace
{
const Intersection& intersectionAt(std::span<const Intersection> intersections, std::size_t index)
{
    if (index >= intersections.size())
    {
        throw std::out_of_range("Intersection index lies outside the list");
    }

    return intersections[index];
}

double mediumIndex(const std::vector<const Intersection*>& media)
{
    return media.empty() ? detail::airIndex : media.back()->object().material().refractiveIndex();
}

bool sameDistance(double a, double b)
{
    constexpr double tolerance = 16.0 * std::numeric_limits<double>::epsilon();
    return std::abs(a - b) <= tolerance * std::max({1.0, std::abs(a), std::abs(b)});
}
}

std::optional<Intersection> hit(std::span<const Intersection> intersections)
{
    std::optional<Intersection> closest;

    for (const Intersection& intersection : intersections)
    {
        if (intersection.t() >= 0.0 && (!closest || intersection.t() < closest->t()))
        {
            closest = intersection;
        }
    }

    return closest;
}

HitComputations::HitComputations(const Intersection& intersection, const Ray& ray)
    : intersection_(intersection), point_(ray.position(intersection.t())), eye_(-ray.direction()),
      normal_(intersection.object().normalAt(point_)), inside_(dot(normal_, eye_) < 0.0)
{
    if (inside_)
    {
        normal_ = -normal_;
    }
}

HitComputations::HitComputations(std::span<const Intersection> intersections, std::size_t index, const Ray& ray)
    : HitComputations(intersectionAt(intersections, index), ray)
{
    const auto& target = intersections[index];
    if (target.medium_)
    {
        // 共边三角形可同时命中，使用本次穿越的第一个命中计算折射率。
        for (std::size_t i = index; i > 0 && sameDistance(intersections[i - 1].t(), target.t()); --i)
        {
            const auto& previous = intersections[i - 1];
            if (previous.medium_ == target.medium_ && previous.entering_ == target.entering_)
            {
                index = i - 1;
            }
        }
    }

    std::vector<const Intersection*> media;
    // 基本形体按奇偶切换，网格由几何面方向确定进入或离开。
    for (std::size_t i = 0; i <= index; ++i)
    {
        if (i == index)
        {
            n1_ = mediumIndex(media);
        }

        const auto& boundary = intersections[i];
        const auto active = std::find_if(media.begin(), media.end(), [&](const Intersection* entry)
        {
            return boundary.medium_ ? entry->medium_ == boundary.medium_
                                    : &entry->object() == &boundary.object();
        });
        const bool entering = boundary.medium_ ? boundary.entering_ : active == media.end();
        if (entering && active == media.end())
        {
            media.push_back(&boundary);
        }
        else if (!entering && active != media.end())
        {
            media.erase(active);
        }
    }

    n2_ = mediumIndex(media);
}

Tuple HitComputations::overPoint() const
{
    // Offset secondary rays to avoid intersecting their starting surface.
    return point_ + normal_ * detail::epsilon;
}

Tuple HitComputations::underPoint() const
{
    return point_ - normal_ * detail::epsilon;
}

Tuple HitComputations::reflection() const
{
    return reflect(-eye_, normal_);
}

double HitComputations::schlick() const
{
    double cosine = std::clamp(dot(normalize(eye_), normal_), 0.0, 1.0);

    if (n1_ > n2_)
    {
        const double ratio = n1_ / n2_;
        const double sinSquared = ratio * ratio * (1.0 - cosine * cosine);

        if (sinSquared > 1.0)
        {
            return 1.0;
        }

        cosine = std::sqrt(1.0 - sinSquared);
    }

    const double ratio = (n1_ - n2_) / (n1_ + n2_);
    const double normalReflectance = ratio * ratio;
    return normalReflectance + (1.0 - normalReflectance) * std::pow(1.0 - cosine, 5.0);
}
}
