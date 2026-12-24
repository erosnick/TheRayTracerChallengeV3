#include "Camera.h"

#include <algorithm>
#include <cmath>

namespace raytracer
{
    namespace
    {
        constexpr double fullAngle = 2.0;
    }

    Camera::Camera(std::size_t horizontalSize, std::size_t verticalSize, double fieldOfView)
        : horizontalSize_(horizontalSize), verticalSize_(verticalSize), fieldOfView_(fieldOfView)
    {
        const double halfView = std::tan(fieldOfView_ / fullAngle);
        const double aspect = static_cast<double>(horizontalSize_) / static_cast<double>(verticalSize_);

        if (aspect >= 1.0)
        {
            halfWidth_ = halfView;
            halfHeight_ = halfView / aspect;
        }
        else
        {
            halfWidth_ = halfView * aspect;
            halfHeight_ = halfView;
        }

        pixelSize_ = (halfWidth_ * fullAngle) / static_cast<double>(horizontalSize_);
    }

    void Camera::setTransform(const Matrix<4>& transform)
    {
        inverse_ = transform.inverse();
        transform_ = transform;
    }

    Ray Camera::rayForPixel(std::size_t x, std::size_t y) const
    {
        const double xOffset = (static_cast<double>(x) + 0.5) * pixelSize_;
        const double yOffset = (static_cast<double>(y) + 0.5) * pixelSize_;
        const double worldX = halfWidth_ - xOffset;
        const double worldY = halfHeight_ - yOffset;
        const Tuple origin = inverse_ * point(0, 0, 0);
        const Tuple pixel = inverse_ * point(worldX, worldY, -1);

        return {origin, normalize(pixel - origin)};
    }

    Canvas Camera::render(const World& world) const
    {
        Canvas image(horizontalSize_, verticalSize_);

        for (std::size_t y = 0; y < verticalSize_; ++y)
        {
            for (std::size_t x = 0; x < horizontalSize_; ++x)
            {
                image.writePixel(x, y, world.colorAt(rayForPixel(x, y)));
            }
        }

        return image;
    }
}
