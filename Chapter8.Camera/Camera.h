#pragma once

#include "../Chapter2.Canvas/Canvas.h"
#include "../Chapter7.MakingAScene/World.h"

#include <cstddef>

namespace raytracer
{
class Camera
{
public:
    Camera(std::size_t horizontalSize, std::size_t verticalSize, double fieldOfView);

    std::size_t horizontalSize() const { return horizontalSize_; }
    std::size_t verticalSize() const { return verticalSize_; }
    double fieldOfView() const { return fieldOfView_; }
    double pixelSize() const { return pixelSize_; }
    const Matrix<4>& transform() const { return transform_; }
    void setTransform(const Matrix<4>& transform);

    Ray rayForPixel(std::size_t x, std::size_t y) const;
    Canvas render(const World& world) const;

private:
    std::size_t horizontalSize_;
    std::size_t verticalSize_;
    double fieldOfView_;
    double pixelSize_;
    double halfWidth_;
    double halfHeight_;
    Matrix<4> transform_ = Matrix<4>::identity();
    Matrix<4> inverse_ = Matrix<4>::identity();
};
}
