#include "Renderer.h"
#include "RenderLog.h"
#include "ShaderFiles.h"
#include "PointShadows.h"

#include <algorithm>
#include <cstddef>
#include <cmath>
#include <limits>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace scene_editor
{
    namespace
    {
        constexpr int kSphereSegments = 48;
        constexpr int kSphereRings = 24;
        constexpr float kSphereHalfExtent = 1.0f;
        constexpr float kPlaneHalfExtent = 0.5f;
        constexpr float kCubeHalfExtent = 1.0f;
        constexpr float kParallelEpsilon = 1e-6f;
        constexpr float kPi = 3.14159265358979323846f;
        constexpr int kCubeFaceCount = 6;
        constexpr float kCubeFieldOfView = 90.0f;



        glm::mat4 Model(const SceneObject& object)
        {
            const auto size = object.PlaneSize();
            const auto dimensions = object.Type() == ObjectType::Sphere
                ? glm::vec3(object.Radius())
                : object.Type() == ObjectType::Plane
                    ? glm::vec3(size.x, 1.0f, size.y)
                    : glm::vec3(1.0f);
            return glm::scale(object.GetTransform().Matrix(), dimensions);
        }
    }

    bool Renderer::Init(std::string& error)
    {
        if (!CreateShader(error) || !CreateShadowShader(error)
            || !CreateShadowMap(error) || !CreateMeshes())
        {
            Shutdown();
            if (error.empty())
            {
                error = "OpenGL 初始化失败";
            }
            return false;
        }
        return true;
    }

    void Renderer::Shutdown()
    {
        DeleteFramebuffer();
        glDeleteFramebuffers(1, &shadowFramebuffer_);
        glDeleteTextures(1, &shadowTexture_);
        glDeleteProgram(shadowProgram_);
        shadowFramebuffer_ = shadowTexture_ = shadowProgram_ = 0;
        glDeleteTextures(kIblTextures, iblTextures_.data());
        iblTextures_.fill(0);
        iblData_.reset();
        shadowScene_.reset();
        DeleteMesh(sphere_);
        DeleteMesh(plane_);
        DeleteMesh(cube_);
        for (auto& [id, mesh] : objectMeshes_)
        {
            DeleteMesh(mesh);
        }
        objectMeshes_.clear();
        if (program_ != 0)
        {
            glDeleteProgram(program_);
            program_ = 0;
        }
    }

    void Renderer::Resize(int width, int height)
    {
        if (width <= 0 || height <= 0 || (width == width_ && height == height_))
        {
            return;
        }

        std::string error;
        if (!CreateFramebuffer(width, height, error))
        {
            width_ = 0;
            height_ = 0;
        }
    }

    void Renderer::Render(const Scene& scene, const Camera& camera)
    {
#if defined(_DEBUG)
        const bool vertexChanged = shader_files::Changed(L"OpenGL/Raster.vert", vertexStamp_);
        const bool fragmentChanged = shader_files::Changed(L"OpenGL/Raster.frag", fragmentStamp_);
        if (vertexChanged || fragmentChanged)
        {
            std::string error;
            if (!CreateShader(error))
            {
                ReportRenderError("OpenGL Shader reload failed: " + error);
            }
        }
        const bool shadowChanged = shader_files::Changed(L"OpenGL/Shadow.frag", shadowStamp_);
        if (vertexChanged || shadowChanged)
        {
            std::string error;
            if (!CreateShadowShader(error))
            {
                ReportRenderError("Shadow reload failed: " + error);
            }
        }
#endif
        const bool hasIbl = UploadIbl(scene.GetEnvironment());

        // 新建场景或删除对象后释放旧网格，避免复用场景内 ID。
        for (auto it = objectMeshes_.begin(); it != objectMeshes_.end();)
        {
            const auto* object = scene.Find(it->first);
            if (object && object->Type() == ObjectType::Mesh)
            {
                ++it;
                continue;
            }

            DeleteMesh(it->second);
            it = objectMeshes_.erase(it);
        }

        if (framebuffer_ == 0 || width_ <= 0 || height_ <= 0)
        {
            return;
        }

        const glm::vec3 background(kCornflowerBlue[0], kCornflowerBlue[1], kCornflowerBlue[2]);
        const auto projection = camera.Projection(static_cast<float>(width_) / static_cast<float>(height_));

        const SceneObject* reflectionPlane = nullptr;
        for (const auto& object : scene.Objects())
        {
            if (object.Visible() && object.Type() == ObjectType::Plane
                && object.Material().Reflective() > 0.0f)
            {
                reflectionPlane = &object;
                break;
            }
        }

        const SceneObject* cubeSphere = nullptr;
        for (const auto& object : scene.Objects())
        {
            if (object.Visible() && object.Type() == ObjectType::Sphere
                && object.Material().Reflective() > 0.0f)
            {
                cubeSphere = &object;
                break;
            }
        }
        const glm::vec3 cubeCenter = cubeSphere
            ? glm::vec3(Model(*cubeSphere) * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f))
            : glm::vec3(0.0f);
        const bool hasCubeReflection = cubeSphere && cubeReflectionFramebuffer_ != 0;

        glm::mat4 reflectionViewProjection(1.0f);
        glm::vec4 clipPlane(0.0f);
        glm::vec3 reflectionEye(0.0f);
        bool hasReflection = false;
        if (reflectionPlane)
        {
            const auto planeModel = Model(*reflectionPlane);
            const auto inversePlane = glm::inverse(planeModel);
            const auto planePoint = glm::vec3(planeModel * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
            auto planeNormal = glm::normalize(glm::mat3(glm::transpose(inversePlane))
                * glm::vec3(0.0f, 1.0f, 0.0f));
            if (glm::dot(camera.Position() - planePoint, planeNormal) < 0.0f)
            {
                planeNormal = -planeNormal;
            }
            const auto reflectPoint = [&](const glm::vec3& point)
            {
                return point - 2.0f * glm::dot(point - planePoint, planeNormal) * planeNormal;
            };
            reflectionEye = reflectPoint(camera.Position());
            const auto reflectionTarget = reflectPoint(camera.Target());
            const auto reflectionUp = glm::normalize(camera.Up()
                - 2.0f * glm::dot(camera.Up(), planeNormal) * planeNormal);
            if (glm::length(reflectionTarget - reflectionEye) > kParallelEpsilon
                && glm::length(glm::cross(reflectionTarget - reflectionEye, reflectionUp)) > kParallelEpsilon)
            {
                const auto reflectionView = glm::lookAt(reflectionEye, reflectionTarget, reflectionUp);
                reflectionViewProjection = projection * reflectionView;
                clipPlane = glm::vec4(planeNormal, -glm::dot(planeNormal, planePoint));
                hasReflection = reflectionFramebuffer_ != 0;
            }
        }

        RenderShadows(scene);
        glActiveTexture(GL_TEXTURE0 + kShadowTextureUnit);
        glBindTexture(GL_TEXTURE_CUBE_MAP, shadowTexture_);
        glActiveTexture(GL_TEXTURE0);
        glUseProgram(program_);
        if (!hasIbl)
        {
            glUniform4f(iblDataLocation_, 0.0f, 0.0f, 0.0f, 0.0f);
        }
        glUniform1i(shadowEnabledLocation_, scene.Light().RasterShadows());
        glUniform1i(shadowMapLocation_, kShadowTextureUnit);
        glUniform1f(shadowFarLocation_, shadowFar_);
        glUniform1f(shadowTexelLocation_, 2.0f / kShadowSize);
        glUniform1f(shadowNearLocation_, kShadowNear);
        glUniform3fv(lightLocation_, 1, &scene.Light().Position().x);
        glUniform3fv(intensityLocation_, 1, &scene.Light().Intensity().x);
        const auto lightDirection = scene.Light().DirectionData();
        glUniform4fv(lightDirectionLocation_, 1, &lightDirection.x);
        glUniform1i(lightTypeLocation_, static_cast<int>(scene.Light().Type()));
        glUniform1f(innerConeLocation_, scene.Light().IntensityData().w);
        glUniformMatrix4fv(directionalShadowLocation_, 1, GL_FALSE, &directionalShadow_[0][0]);
        glUniformMatrix4fv(reflectionViewProjectionLocation_, 1, GL_FALSE, &reflectionViewProjection[0][0]);
        glUniform1i(reflectionTextureLocation_, 0);
        glUniform1i(cubeReflectionTextureLocation_, 1);

        const auto drawScene = [&](const glm::mat4& view, const glm::mat4& drawProjection,
                                   const glm::vec3& eye, bool auxiliaryPass, bool clipPass,
                                   std::uint64_t excludedId)
        {
            glUniformMatrix4fv(viewLocation_, 1, GL_FALSE, &view[0][0]);
            glUniformMatrix4fv(projectionLocation_, 1, GL_FALSE, &drawProjection[0][0]);
            glUniform3fv(eyeLocation_, 1, &eye.x);
            glUniform1i(reflectionPassLocation_, auxiliaryPass);
            glUniform1i(clipEnabledLocation_, clipPass && hasReflection);
            glUniform4fv(clipPlaneLocation_, 1, &clipPlane.x);

            if (!auxiliaryPass)
            {
                const auto grid = glm::scale(glm::mat4(1.0f), glm::vec3(kGridExtent, 1.0f, kGridExtent));
                glUniform1i(gridLocation_, GL_TRUE);
                glUniform1i(reflectionEnabledLocation_, GL_FALSE);
                glUniform1i(cubeReflectionEnabledLocation_, GL_FALSE);
                glUniform1f(reflectiveLocation_, 0.0f);
                glUniform3fv(colorLocation_, 1, &background.x);
                glUniformMatrix4fv(modelLocation_, 1, GL_FALSE, &grid[0][0]);
                glBindVertexArray(plane_.vao);
                // 只叠加网格线，保留清屏色或 HDRI。
                glEnable(GL_BLEND);
                glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
                glDepthMask(GL_FALSE);
                glDrawElements(GL_TRIANGLES, plane_.indexCount, GL_UNSIGNED_INT, nullptr);
                glDepthMask(GL_TRUE);
                glDisable(GL_BLEND);
                glUniform1i(gridLocation_, GL_FALSE);
            }

            glDepthFunc(GL_LEQUAL);
            const auto draw = [&](const SceneObject& object)
            {
                if (!object.Visible() || (auxiliaryPass && object.Id() == excludedId))
                {
                    return;
                }

                const auto model = Model(object);
                const auto* mesh = MeshFor(object);
                if (!mesh)
                {
                    return;
                }
                const auto& material = object.Material();
                glUniform4f(materialLocation_, material.Ambient(), material.Diffuse(), material.Specular(), material.Shininess());
                glUniform4f(pbrLocation_, material.PbrEnabled() ? 1.0f : 0.0f,
                    material.Metallic(), material.Roughness(), 0.0f);
                glUniformMatrix4fv(modelLocation_, 1, GL_FALSE, &model[0][0]);
                const auto inverseModel = glm::inverse(model);
                const auto& pattern = material.Pattern();
                const auto patternTransform = pattern.GetTransform().Matrix();
                const auto inversePattern = glm::inverse(patternTransform);
                const float gradientOffset = object.Type() == ObjectType::Sphere
                    ? kSphereHalfExtent : object.Type() == ObjectType::Plane
                        ? kPlaneHalfExtent : kCubeHalfExtent;
                const float gradientRepeats = std::abs(object.GetTransform().Scale().x);
                glUniformMatrix4fv(inverseModelLocation_, 1, GL_FALSE, &inverseModel[0][0]);
                glUniformMatrix4fv(inversePatternLocation_, 1, GL_FALSE, &inversePattern[0][0]);
                glUniform1i(planeLocation_, object.Type() == ObjectType::Plane);
                glUniform1i(patternTypeLocation_, pattern.Enabled() ? static_cast<int>(pattern.Type()) + 1 : 0);
                glUniform3fv(patternALocation_, 1, &pattern.A().x);
                glUniform3fv(patternBLocation_, 1, &pattern.B().x);
                glUniform1f(gradientOffsetLocation_, gradientOffset);
                glUniform1f(gradientRepeatsLocation_, gradientRepeats);
                glUniformMatrix4fv(gradientTransformLocation_, 1, GL_FALSE, &patternTransform[0][0]);
                const auto& noise = pattern.Noise();
                glUniform4f(perlinLocation_, noise.enabled() ? 1.0f : 0.0f,
                    noise.strength(), noise.frequency(), 0.0f);
                glUniform3fv(colorLocation_, 1, &object.Color().x);
                const bool objectReflection = !auxiliaryPass && hasReflection
                    && reflectionPlane && object.Id() == reflectionPlane->Id();
                const bool objectCubeReflection = !auxiliaryPass && hasCubeReflection
                    && cubeSphere && object.Id() == cubeSphere->Id();
                glUniform1i(reflectionEnabledLocation_, objectReflection);
                glUniform1i(cubeReflectionEnabledLocation_, objectCubeReflection);
                glUniform1f(reflectiveLocation_, objectReflection || objectCubeReflection
                    ? material.Reflective() : 0.0f);
                glUniform1i(selectedLocation_, !auxiliaryPass && object.Id() == scene.SelectedId());
                glBindVertexArray(mesh->vao);
                glDrawElements(GL_TRIANGLES, mesh->indexCount, GL_UNSIGNED_INT, nullptr);
            };

            for (const auto& object : scene.Objects())
            {
                if (auxiliaryPass || object.Id() != scene.SelectedId())
                {
                    draw(object);
                }
            }
            if (!auxiliaryPass)
            {
                if (const auto* selected = scene.Find(scene.SelectedId()); selected && selected->Visible())
                {
                    draw(*selected);
                }
            }
            glDepthFunc(GL_LESS);
        };

        glEnable(GL_DEPTH_TEST);
        if (hasReflection)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, reflectionFramebuffer_);
            glViewport(0, 0, width_, height_);
            glClearColor(background.r, background.g, background.b, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, 0);
            const auto planeModel = Model(*reflectionPlane);
            const auto planePoint = glm::vec3(planeModel * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
            auto planeNormal = glm::normalize(glm::mat3(glm::transpose(glm::inverse(planeModel)))
                * glm::vec3(0.0f, 1.0f, 0.0f));
            if (glm::dot(camera.Position() - planePoint, planeNormal) < 0.0f)
            {
                planeNormal = -planeNormal;
            }
            const auto reflectPoint = [&](const glm::vec3& point)
            {
                return point - 2.0f * glm::dot(point - planePoint, planeNormal) * planeNormal;
            };
            const auto reflectedTarget = reflectPoint(camera.Target());
            const auto reflectedUp = glm::normalize(camera.Up()
                - 2.0f * glm::dot(camera.Up(), planeNormal) * planeNormal);
            const auto reflectionView = glm::lookAt(reflectionEye, reflectedTarget, reflectedUp);
            if (hasIbl && scene.GetEnvironment().Background())
            {
                DrawSky(reflectionView, projection, reflectionEye);
            }
            drawScene(reflectionView, projection, reflectionEye, true, true, reflectionPlane->Id());
        }

        if (hasCubeReflection)
        {
            const int cubeSize = std::min(width_, height_);
            const auto cubeProjection = glm::perspective(glm::radians(kCubeFieldOfView),
                1.0f, kNearPlane, kFarPlane);
            constexpr glm::vec3 directions[] = {
                {1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f},
                {0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 0.0f},
                {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, -1.0f}
            };
            constexpr glm::vec3 ups[] = {
                {0.0f, -1.0f, 0.0f}, {0.0f, -1.0f, 0.0f},
                {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, -1.0f},
                {0.0f, -1.0f, 0.0f}, {0.0f, -1.0f, 0.0f}
            };
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, 0);
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
            for (int face = 0; face < kCubeFaceCount; ++face)
            {
                glBindFramebuffer(GL_FRAMEBUFFER, cubeReflectionFramebuffer_);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                    GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, cubeReflectionTexture_, 0);
                glViewport(0, 0, cubeSize, cubeSize);
                glClearColor(background.r, background.g, background.b, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                const auto view = glm::lookAt(cubeCenter, cubeCenter + directions[face], ups[face]);
                if (hasIbl && scene.GetEnvironment().Background())
                {
                    DrawSky(view, cubeProjection, cubeCenter);
                }
                drawScene(view, cubeProjection, cubeCenter, true, false, cubeSphere->Id());
            }
        }

        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
        glViewport(0, 0, width_, height_);
        glClearColor(background.r, background.g, background.b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        const auto view = camera.View();
        if (hasIbl && scene.GetEnvironment().Background())
        {
            DrawSky(view, projection, camera.Position());
        }
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, reflectionTexture_);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_CUBE_MAP, cubeReflectionTexture_);
        drawScene(view, projection, camera.Position(), false, false, 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
        glBindVertexArray(0);
        glUseProgram(0);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    GLuint Renderer::Texture() const
    {
        return colorTexture_;
    }

    bool Renderer::Pick(const Scene& scene, const Camera& camera, const glm::vec2& mouse, const glm::vec2& origin, const glm::vec2& size, std::uint64_t& id) const
    {
        if (size.x <= 0.0f || size.y <= 0.0f || glm::any(glm::lessThan(mouse, origin))
            || glm::any(glm::greaterThanEqual(mouse, origin + size)))
        {
            return false;
        }

        // 把鼠标屏幕坐标变换到NDC空间
        const float ndcX = ((mouse.x - origin.x) / size.x) * 2.0f - 1.0f;
        const float ndcY = 1.0f - ((mouse.y - origin.y) / size.y) * 2.0f;

        // 构建近裁剪面点并变换到相机空间
        const auto nearPoint = glm::inverse(camera.Projection(size.x / size.y)) * glm::vec4(ndcX, ndcY, -1.0f, 1.0f);

        // 这里有一个关系：
		// 世界近裁剪面点 = 相机位置 + 相机旋转 × 相机空间近裁剪面向量
		// const glm::vec4 nearWorldH = inverseView* nearPoint;
		// const glm::vec3 nearWorld = glm::vec3(nearWorldH) / nearWorldH.w;
		// const glm::vec3 ray = nearWorld - camera.Position();
		// const glm::vec3 rayOrigin = nearWorld;

        const auto inverseView = glm::inverse(camera.View());
		const glm::vec3 nearView = glm::vec3(nearPoint) / nearPoint.w;
		const glm::vec3 cameraToNear = glm::mat3(inverseView) * nearView;
		const glm::vec3 rayOrigin = camera.Position() + cameraToNear;
		const glm::vec3 rayDirection = glm::normalize(cameraToNear);

        float bestDistance = glm::length(cameraToNear) * (kFarPlane / kNearPlane - 1.0f);
        std::uint64_t bestId = 0;
        for (const auto& object : scene.Objects())
        {
            if (!object.Visible())
            {
                continue;
            }

            const auto inverseModel = glm::inverse(Model(object));
            const glm::vec3 originLocal = inverseModel * glm::vec4(rayOrigin, 1.0f);
            // Leave the direction unnormalized so distances remain comparable across scales.
            const auto direction = glm::mat3(inverseModel) * rayDirection;
            float distance = -1.0f;
            if (object.Type() == ObjectType::Sphere)
            {
                const float a = glm::dot(direction, direction);
                const float b = glm::dot(originLocal, direction);
                const float c = glm::dot(originLocal, originLocal) - 1.0f;
                const float discriminant = b * b - a * c;
                if (discriminant < 0.0f)
                {
                    continue;
                }

                const float root = std::sqrt(discriminant);
                const float first = (-b - root) / a;
                distance = first >= 0.0f ? first : (-b + root) / a;
            }
            else if (object.Type() == ObjectType::Plane)
            {
                const auto normal = glm::transpose(glm::mat3(inverseModel))[1];
                if (std::abs(direction.y) <= kParallelEpsilon * glm::length(normal))
                {
                    continue;
                }

                distance = -originLocal.y / direction.y;
                const auto hit = originLocal + direction * distance;
                if (std::abs(hit.x) > kPlaneHalfExtent || std::abs(hit.z) > kPlaneHalfExtent)
                {
                    continue;
                }
            }
            else if (object.Type() == ObjectType::Cube)
            {
                const auto checkAxis = [](float origin, float direction)
                {
                    if (std::abs(direction) <= kParallelEpsilon)
                    {
                        return origin >= -kCubeHalfExtent && origin <= kCubeHalfExtent
                            ? glm::vec2(-std::numeric_limits<float>::infinity(),
                                std::numeric_limits<float>::infinity())
                            : glm::vec2(1.0f, -1.0f);
                    }
                    const float first = (-kCubeHalfExtent - origin) / direction;
                    const float second = (kCubeHalfExtent - origin) / direction;
                    return glm::vec2(std::min(first, second), std::max(first, second));
                };
                const auto x = checkAxis(originLocal.x, direction.x);
                const auto y = checkAxis(originLocal.y, direction.y);
                const auto z = checkAxis(originLocal.z, direction.z);
                const float minimum = std::max({x.x, y.x, z.x});
                const float maximum = std::min({x.y, y.y, z.y});
                if (minimum > maximum)
                {
                    continue;
                }
                distance = minimum >= 0.0f ? minimum : maximum;
            }
            else
            {
                for (std::size_t index = 0; index + 2 < object.MeshIndices().size(); index += 3)
                {
                    const auto readVertex = [&](std::size_t offset)
                    {
                        return object.MeshPositions()[object.MeshIndices()[offset]];
                    };
                    const glm::vec3 a = readVertex(index);
                    const glm::vec3 b = readVertex(index + 1);
                    const glm::vec3 c = readVertex(index + 2);
                    const glm::vec3 edge1 = b - a;
                    const glm::vec3 edge2 = c - a;
                    const glm::vec3 crossDirection = glm::cross(direction, edge2);
                    const float determinant = glm::dot(edge1, crossDirection);
                    if (std::abs(determinant) <= kParallelEpsilon)
                    {
                        continue;
                    }
                    const float inverse = 1.0f / determinant;
                    const glm::vec3 delta = originLocal - a;
                    const float u = inverse * glm::dot(delta, crossDirection);
                    if (u < 0.0f || u > 1.0f)
                    {
                        continue;
                    }
                    const glm::vec3 crossDelta = glm::cross(delta, edge1);
                    const float v = inverse * glm::dot(direction, crossDelta);
                    if (v < 0.0f || u + v > 1.0f)
                    {
                        continue;
                    }
                    const float candidate = inverse * glm::dot(edge2, crossDelta);
                    if (candidate >= 0.0f && candidate <= bestDistance)
                    {
                        distance = candidate;
                        bestDistance = candidate;
                    }
                }
            }

            if (distance >= 0.0f && distance <= bestDistance)
            {
                bestDistance = distance;
                bestId = object.Id();
            }
        }

        if (bestId == 0)
        {
            return false;
        }
        id = bestId;
        return true;
    }

    bool Renderer::CreateShader(std::string& error)
    {
        std::string vertexSource;
        std::string fragmentSource;
        auto vertexStamp = vertexStamp_;
        auto fragmentStamp = fragmentStamp_;
        if (!shader_files::Read(L"OpenGL/Raster.vert", vertexSource, vertexStamp, error)
            || !shader_files::Read(L"OpenGL/Raster.frag", fragmentSource, fragmentStamp, error))
        {
            return false;
        }

        const GLuint vertexShader = glCreateShader(GL_VERTEX_SHADER);
        const GLuint fragmentShader = glCreateShader(GL_FRAGMENT_SHADER);
        if (!Compile(vertexShader, vertexSource, error)
            || !Compile(fragmentShader, fragmentSource, error))
        {
            glDeleteShader(vertexShader);
            glDeleteShader(fragmentShader);
            return false;
        }

        const GLuint candidate = glCreateProgram();
        glAttachShader(candidate, vertexShader);
        glAttachShader(candidate, fragmentShader);
        glLinkProgram(candidate);
        glDeleteShader(vertexShader);
        glDeleteShader(fragmentShader);

        GLint linked = GL_FALSE;
        glGetProgramiv(candidate, GL_LINK_STATUS, &linked);
        if (linked == GL_FALSE)
        {
            char log[1024]{};
            glGetProgramInfoLog(candidate, sizeof(log), nullptr, log);
            error = log;
            glDeleteProgram(candidate);
            return false;
        }

        modelLocation_ = glGetUniformLocation(candidate, "uModel");
        viewLocation_ = glGetUniformLocation(candidate, "uView");
        projectionLocation_ = glGetUniformLocation(candidate, "uProjection");
        colorLocation_ = glGetUniformLocation(candidate, "uColor");
        inverseModelLocation_ = glGetUniformLocation(candidate, "uInverseModel");
        inversePatternLocation_ = glGetUniformLocation(candidate, "uInversePattern");
        planeLocation_ = glGetUniformLocation(candidate, "uPlane");
        patternTypeLocation_ = glGetUniformLocation(candidate, "uPatternType");
        patternALocation_ = glGetUniformLocation(candidate, "uPatternA");
        patternBLocation_ = glGetUniformLocation(candidate, "uPatternB");
        gradientOffsetLocation_ = glGetUniformLocation(candidate, "uGradientOffset");
        gradientRepeatsLocation_ = glGetUniformLocation(candidate, "uGradientRepeats");
        gradientTransformLocation_ = glGetUniformLocation(candidate, "uGradientTransform");
        perlinLocation_ = glGetUniformLocation(candidate, "uPerlin");
        selectedLocation_ = glGetUniformLocation(candidate, "uSelected");
        lightLocation_ = glGetUniformLocation(candidate, "uLight");
        intensityLocation_ = glGetUniformLocation(candidate, "uIntensity");
        lightDirectionLocation_ = glGetUniformLocation(candidate, "uLightDirection");
        lightTypeLocation_ = glGetUniformLocation(candidate, "uLightType");
        innerConeLocation_ = glGetUniformLocation(candidate, "uInnerCone");
        directionalShadowLocation_ = glGetUniformLocation(candidate, "uDirectionalShadow");
        eyeLocation_ = glGetUniformLocation(candidate, "uEye");
        materialLocation_ = glGetUniformLocation(candidate, "uMaterial");
        pbrLocation_ = glGetUniformLocation(candidate, "uPbr");
        gridLocation_ = glGetUniformLocation(candidate, "uGrid");
        reflectionViewProjectionLocation_ = glGetUniformLocation(candidate, "uReflectionViewProjection");
        reflectionEnabledLocation_ = glGetUniformLocation(candidate, "uReflectionEnabled");
        reflectionPassLocation_ = glGetUniformLocation(candidate, "uReflectionPass");
        reflectionTextureLocation_ = glGetUniformLocation(candidate, "uReflectionTexture");
        reflectiveLocation_ = glGetUniformLocation(candidate, "uReflective");
        clipPlaneLocation_ = glGetUniformLocation(candidate, "uClipPlane");
        clipEnabledLocation_ = glGetUniformLocation(candidate, "uClipEnabled");
        cubeReflectionEnabledLocation_ = glGetUniformLocation(candidate, "uCubeReflectionEnabled");
        cubeReflectionTextureLocation_ = glGetUniformLocation(candidate, "uCubeReflectionTexture");
        shadowEnabledLocation_ = glGetUniformLocation(candidate, "uShadowEnabled");
        shadowMapLocation_ = glGetUniformLocation(candidate, "uShadowMap");
        shadowFarLocation_ = glGetUniformLocation(candidate, "uShadowFar");
        shadowTexelLocation_ = glGetUniformLocation(candidate, "uShadowTexel");
        shadowNearLocation_ = glGetUniformLocation(candidate, "uShadowNear");
        skyPassLocation_ = glGetUniformLocation(candidate, "uSkyPass");
        inverseViewProjectionLocation_ = glGetUniformLocation(candidate, "uInverseViewProjection");
        iblDataLocation_ = glGetUniformLocation(candidate, "uIblData");
        iblRotationLocation_ = glGetUniformLocation(candidate, "uIblRotation");
        iblMapLocations_[0] = glGetUniformLocation(candidate, "uIblSky");
        iblMapLocations_[1] = glGetUniformLocation(candidate, "uIblDiffuse");
        iblMapLocations_[2] = glGetUniformLocation(candidate, "uIblSpecular");
        iblMapLocations_[3] = glGetUniformLocation(candidate, "uIblBrdf");
        // 即使 IBL 关闭，Cube 与 2D 采样器也必须绑定不同纹理单元。
        for (int index = 0; index < kIblTextures; ++index)
        {
            glProgramUniform1i(candidate, iblMapLocations_[index], kIblFirstUnit + index);
        }
        const GLuint previous = program_;
        program_ = candidate;
        vertexStamp_ = vertexStamp;
        fragmentStamp_ = fragmentStamp;
        if (previous != 0)
        {
            glDeleteProgram(previous);
        }
        return true;
    }

    Renderer::Mesh* Renderer::MeshFor(const SceneObject& object)
    {
        if (object.Type() == ObjectType::Sphere)
        {
            return &sphere_;
        }
        if (object.Type() == ObjectType::Plane)
        {
            return &plane_;
        }
        if (object.Type() == ObjectType::Cube)
        {
            return &cube_;
        }
        auto& mesh = objectMeshes_[object.Id()];
        if (mesh.modelPath != object.ModelPath() || mesh.source.lock() != object.Geometry())
        {
            DeleteMesh(mesh);
            mesh.source = object.Geometry();
        }
        if (mesh.vao == 0 && !CreateObjectMesh(object, mesh))
        {
            return nullptr;
        }
        return &mesh;
    }

    bool Renderer::UploadIbl(const Environment& environment)
    {
        if (!environment.Enabled())
        {
            return false;
        }
        std::string error;
        const auto data = IblData::Load(environment.Path(), error);
        if (!data)
        {
            ReportRenderError("OpenGL Raster HDRI - " + error);
            return false;
        }
        if (data != iblData_)
        {
            glDeleteTextures(kIblTextures, iblTextures_.data());
            glGenTextures(kIblTextures, iblTextures_.data());
            for (int index = 0; index < kIblTextures; ++index)
            {
                const auto& map = data->Map(index);
                const GLenum target = index == 3 ? GL_TEXTURE_2D : GL_TEXTURE_CUBE_MAP;
                glBindTexture(target, iblTextures_[index]);
                for (int level = 0; level < map.Levels(); ++level)
                {
                    const int size = map.Size(level);
                    if (index == 3)
                    {
                        glTexImage2D(target, level, GL_RG16F, size, size, 0,
                            GL_RGBA, GL_FLOAT, map.Pixels(level).data());
                        continue;
                    }
                    for (int face = 0; face < map.Faces(); ++face)
                    {
                        const auto* pixels = map.Pixels(level).data() + std::size_t(face) * size * size;
                        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, level, GL_RGB16F,
                            size, size, 0, GL_RGBA, GL_FLOAT, pixels);
                    }
                }
                glTexParameteri(target, GL_TEXTURE_MIN_FILTER,
                    index == 2 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
                glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                if (target == GL_TEXTURE_CUBE_MAP)
                {
                    glTexParameteri(target, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
                }
            }
            glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
            glBindTexture(GL_TEXTURE_2D, 0);
            iblData_ = data;
        }
        for (int index = 0; index < kIblTextures; ++index)
        {
            const GLenum target = index == 3 ? GL_TEXTURE_2D : GL_TEXTURE_CUBE_MAP;
            glActiveTexture(GL_TEXTURE0 + kIblFirstUnit + index);
            glBindTexture(target, iblTextures_[index]);
        }
        glActiveTexture(GL_TEXTURE0);
        glUseProgram(program_);
        glUniform4f(iblDataLocation_, 1.0f, environment.Background() ? 1.0f : 0.0f,
            environment.Intensity(), environment.Exposure());
        glUniform1f(iblRotationLocation_, environment.Rotation());
        return true;
    }

    void Renderer::DrawSky(const glm::mat4& view, const glm::mat4& projection,
                           const glm::vec3& eye)
    {
        glUseProgram(program_);
        glUniform1i(skyPassLocation_, GL_TRUE);
        const auto inverseViewProjection = glm::inverse(projection * view);
        glUniformMatrix4fv(inverseViewProjectionLocation_, 1, GL_FALSE,
            &inverseViewProjection[0][0]);
        glUniform3fv(eyeLocation_, 1, &eye.x);
        glBindVertexArray(sphere_.vao);
        glDisable(GL_DEPTH_TEST);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glEnable(GL_DEPTH_TEST);
        glUniform1i(skyPassLocation_, GL_FALSE);
    }

    bool Renderer::CreateShadowShader(std::string& error)
    {
        std::string vertex, fragment;
        std::filesystem::file_time_type vertexStamp, stamp;
        if (!shader_files::Read(L"OpenGL/Raster.vert", vertex, vertexStamp, error)
            || !shader_files::Read(L"OpenGL/Shadow.frag", fragment, stamp, error))
        {
            return false;
        }
        const GLuint vs = glCreateShader(GL_VERTEX_SHADER);
        const GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
        if (!Compile(vs, vertex, error) || !Compile(fs, fragment, error))
        {
            glDeleteShader(vs);
            glDeleteShader(fs);
            return false;
        }
        const GLuint candidate = glCreateProgram();
        glAttachShader(candidate, vs);
        glAttachShader(candidate, fs);
        glLinkProgram(candidate);
        glDeleteShader(vs);
        glDeleteShader(fs);
        GLint linked = GL_FALSE;
        glGetProgramiv(candidate, GL_LINK_STATUS, &linked);
        if (linked == GL_FALSE)
        {
            char log[1024]{};
            glGetProgramInfoLog(candidate, sizeof(log), nullptr, log);
            error = log;
            glDeleteProgram(candidate);
            return false;
        }
        glDeleteProgram(shadowProgram_);
        shadowProgram_ = candidate;
        shadowStamp_ = stamp;
        shadowScene_.reset();
        return true;
    }

    bool Renderer::CreateShadowMap(std::string& error)
    {
        glActiveTexture(GL_TEXTURE0);
        glGenTextures(1, &shadowTexture_);
        glBindTexture(GL_TEXTURE_CUBE_MAP, shadowTexture_);
        for (int face = 0; face < kShadowFaces; ++face)
        {
            glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_DEPTH_COMPONENT32F,
                kShadowSize, kShadowSize, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        }
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &shadowFramebuffer_);
        glBindFramebuffer(GL_FRAMEBUFFER, shadowFramebuffer_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
            GL_TEXTURE_CUBE_MAP_POSITIVE_X, shadowTexture_, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
        if (!complete)
        {
            error = "OpenGL shadow framebuffer incomplete";
        }
        return complete;
    }

    void Renderer::RenderShadows(const Scene& scene)
    {
        // 相机和选择变化不影响灯光空间深度，场景快照只在内容变化时更新。
        if (!scene.Light().RasterShadows() || (shadowScene_ && scene.Matches(*shadowScene_)))
        {
            return;
        }
        shadowFar_ = ShadowFar(scene);
        const auto projection = glm::perspective(glm::radians(kCubeFieldOfView),
            1.0f, kShadowNear, shadowFar_);
        auto views = ShadowViews(scene.Light().Position());
        const bool directional = scene.Light().Type() == LightType::Directional;
        if (directional)
        {
            directionalShadow_ = DirectionalShadow(scene);
            views[0] = glm::mat4(1.0f);
        }
        const auto& shadowProjection = directional ? directionalShadow_ : projection;
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
        glDisable(GL_CULL_FACE);
        glUseProgram(shadowProgram_);
        glUniform3fv(glGetUniformLocation(shadowProgram_, "uLight"), 1, &scene.Light().Position().x);
        glUniform1f(glGetUniformLocation(shadowProgram_, "uShadowFar"), shadowFar_);
        glUniform1i(glGetUniformLocation(shadowProgram_, "uDirectional"), directional);
        glUniformMatrix4fv(glGetUniformLocation(shadowProgram_, "uProjection"),
            1, GL_FALSE, &shadowProjection[0][0]);
        glBindFramebuffer(GL_FRAMEBUFFER, shadowFramebuffer_);
        glViewport(0, 0, kShadowSize, kShadowSize);
        for (int face = 0; face < (directional ? 1 : kShadowFaces); ++face)
        {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, shadowTexture_, 0);
            glClear(GL_DEPTH_BUFFER_BIT);
            glUniformMatrix4fv(glGetUniformLocation(shadowProgram_, "uView"), 1, GL_FALSE, &views[face][0][0]);
            for (const auto& object : scene.Objects())
            {
                if (!object.Visible() || object.Material().Transparency() > 0.0f)
                {
                    continue;
                }
                const auto* mesh = MeshFor(object);
                if (!mesh)
                {
                    continue;
                }
                const auto model = Model(object);
                glUniformMatrix4fv(glGetUniformLocation(shadowProgram_, "uModel"), 1, GL_FALSE, &model[0][0]);
                glBindVertexArray(mesh->vao);
                glDrawElements(GL_TRIANGLES, mesh->indexCount, GL_UNSIGNED_INT, nullptr);
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glUseProgram(0);
        shadowScene_ = scene.Capture();
    }

    bool Renderer::CreateMeshes()
    {
        std::vector<Vertex> sphereVertices;
        std::vector<unsigned int> sphereIndices;
        for (int ring = 0; ring <= kSphereRings; ++ring)
        {
            const float v = static_cast<float>(ring) / static_cast<float>(kSphereRings);
            const float phi = v * kPi;
            for (int segment = 0; segment <= kSphereSegments; ++segment)
            {
                const float u = static_cast<float>(segment) / static_cast<float>(kSphereSegments);
                const float theta = u * kPi * 2.0f;
                const glm::vec3 normal(std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta));
                sphereVertices.push_back({normal, normal});
            }
        }
        for (int ring = 0; ring < kSphereRings; ++ring)
        {
            for (int segment = 0; segment < kSphereSegments; ++segment)
            {
                const unsigned int row = static_cast<unsigned int>(kSphereSegments + 1);
                const unsigned int first = static_cast<unsigned int>(ring) * row + static_cast<unsigned int>(segment);
                const unsigned int second = first + row;
                sphereIndices.insert(sphereIndices.end(), {first, second, first + 1, second, second + 1, first + 1});
            }
        }

        const std::vector<Vertex> planeVertices = {
            {{-kPlaneHalfExtent, 0.0f, -kPlaneHalfExtent}, {0.0f, 1.0f, 0.0f}},
            {{ kPlaneHalfExtent, 0.0f, -kPlaneHalfExtent}, {0.0f, 1.0f, 0.0f}},
            {{ kPlaneHalfExtent, 0.0f,  kPlaneHalfExtent}, {0.0f, 1.0f, 0.0f}},
            {{-kPlaneHalfExtent, 0.0f,  kPlaneHalfExtent}, {0.0f, 1.0f, 0.0f}}
        };
        const std::vector<unsigned int> planeIndices = {0, 1, 2, 0, 2, 3};

        const std::vector<Vertex> cubeVertices = {
            {{-1, -1, -1}, {0, 0, -1}}, {{1, -1, -1}, {0, 0, -1}},
            {{1, 1, -1}, {0, 0, -1}}, {{-1, 1, -1}, {0, 0, -1}},
            {{-1, -1, 1}, {0, 0, 1}}, {{-1, 1, 1}, {0, 0, 1}},
            {{1, 1, 1}, {0, 0, 1}}, {{1, -1, 1}, {0, 0, 1}},
            {{-1, -1, -1}, {-1, 0, 0}}, {{-1, 1, -1}, {-1, 0, 0}},
            {{-1, 1, 1}, {-1, 0, 0}}, {{-1, -1, 1}, {-1, 0, 0}},
            {{1, -1, -1}, {1, 0, 0}}, {{1, -1, 1}, {1, 0, 0}},
            {{1, 1, 1}, {1, 0, 0}}, {{1, 1, -1}, {1, 0, 0}},
            {{-1, 1, -1}, {0, 1, 0}}, {{1, 1, -1}, {0, 1, 0}},
            {{1, 1, 1}, {0, 1, 0}}, {{-1, 1, 1}, {0, 1, 0}},
            {{-1, -1, -1}, {0, -1, 0}}, {{-1, -1, 1}, {0, -1, 0}},
            {{1, -1, 1}, {0, -1, 0}}, {{1, -1, -1}, {0, -1, 0}}
        };
        const std::vector<unsigned int> cubeIndices = {
            0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7,
            8, 9, 10, 8, 10, 11, 12, 13, 14, 12, 14, 15,
            16, 17, 18, 16, 18, 19, 20, 21, 22, 20, 22, 23
        };

        const auto createMesh = [](const std::vector<Vertex>& vertices, const std::vector<unsigned int>& indices, Mesh& mesh)
        {
            glGenVertexArrays(1, &mesh.vao);
            glGenBuffers(1, &mesh.vbo);
            glGenBuffers(1, &mesh.ebo);
            glBindVertexArray(mesh.vao);
            glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(Vertex)), vertices.data(), GL_STATIC_DRAW);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ebo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(unsigned int)), indices.data(), GL_STATIC_DRAW);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, position)));
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, normal)));
            glBindVertexArray(0);
            mesh.indexCount = static_cast<GLsizei>(indices.size());
        };

        createMesh(sphereVertices, sphereIndices, sphere_);
        createMesh(planeVertices, planeIndices, plane_);
        createMesh(cubeVertices, cubeIndices, cube_);
        return true;
    }

    bool Renderer::CreateObjectMesh(const SceneObject& object, Mesh& mesh)
    {
        if (object.MeshPositions().empty() || object.MeshIndices().empty()
            || object.MeshPositions().size() != object.MeshNormals().size())
        {
            return false;
        }

        std::vector<Vertex> vertices;
        vertices.reserve(object.MeshPositions().size());
        for (std::size_t index = 0; index < object.MeshPositions().size(); ++index)
        {
            vertices.push_back({object.MeshPositions()[index], object.MeshNormals()[index]});
        }
        const auto createMesh = [](const std::vector<Vertex>& values,
                                   const std::vector<std::uint32_t>& indices, Mesh& target)
        {
            glGenVertexArrays(1, &target.vao);
            glGenBuffers(1, &target.vbo);
            glGenBuffers(1, &target.ebo);
            glBindVertexArray(target.vao);
            glBindBuffer(GL_ARRAY_BUFFER, target.vbo);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(values.size() * sizeof(Vertex)),
                values.data(), GL_STATIC_DRAW);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, target.ebo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                static_cast<GLsizeiptr>(indices.size() * sizeof(std::uint32_t)),
                indices.data(), GL_STATIC_DRAW);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                reinterpret_cast<void*>(offsetof(Vertex, position)));
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                reinterpret_cast<void*>(offsetof(Vertex, normal)));
            glBindVertexArray(0);
            target.indexCount = static_cast<GLsizei>(indices.size());
        };
        createMesh(vertices, object.MeshIndices(), mesh);
        mesh.modelPath = object.ModelPath();
        return true;
    }

    bool Renderer::CreateFramebuffer(int width, int height, std::string& error)
    {
        DeleteFramebuffer();
        glGenFramebuffers(1, &framebuffer_);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
        glGenTextures(1, &colorTexture_);
        glBindTexture(GL_TEXTURE_2D, colorTexture_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTexture_, 0);

        glGenRenderbuffers(1, &depthBuffer_);
        glBindRenderbuffer(GL_RENDERBUFFER, depthBuffer_);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depthBuffer_);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glReadBuffer(GL_COLOR_ATTACHMENT0);

        const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        if (!complete)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            error = "OpenGL framebuffer 创建失败";
            DeleteFramebuffer();
            return false;
        }

        glGenFramebuffers(1, &reflectionFramebuffer_);
        glBindFramebuffer(GL_FRAMEBUFFER, reflectionFramebuffer_);
        glGenTextures(1, &reflectionTexture_);
        glBindTexture(GL_TEXTURE_2D, reflectionTexture_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, reflectionTexture_, 0);

        glGenRenderbuffers(1, &reflectionDepthBuffer_);
        glBindRenderbuffer(GL_RENDERBUFFER, reflectionDepthBuffer_);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                                  GL_RENDERBUFFER, reflectionDepthBuffer_);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glReadBuffer(GL_COLOR_ATTACHMENT0);

        const bool reflectionComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        if (!reflectionComplete)
        {
            error = "OpenGL reflection framebuffer 创建失败";
            DeleteReflectionFbo();
        }

        glGenFramebuffers(1, &cubeReflectionFramebuffer_);
        glBindFramebuffer(GL_FRAMEBUFFER, cubeReflectionFramebuffer_);
        glGenTextures(1, &cubeReflectionTexture_);
        glBindTexture(GL_TEXTURE_CUBE_MAP, cubeReflectionTexture_);
        const int cubeSize = std::min(width, height);
        for (int face = 0; face < kCubeFaceCount; ++face)
        {
            glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_RGBA8,
                cubeSize, cubeSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

        glGenRenderbuffers(1, &cubeReflectionDepthBuffer_);
        glBindRenderbuffer(GL_RENDERBUFFER, cubeReflectionDepthBuffer_);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, cubeSize, cubeSize);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
            GL_RENDERBUFFER, cubeReflectionDepthBuffer_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
            GL_TEXTURE_CUBE_MAP_POSITIVE_X, cubeReflectionTexture_, 0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glReadBuffer(GL_COLOR_ATTACHMENT0);

        const bool cubeComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER)
            == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (!cubeComplete)
        {
            error = "OpenGL cubemap framebuffer 创建失败";
            DeleteCubeReflectionFbo();
        }
        width_ = width;
        height_ = height;
        return true;
    }

    bool Renderer::Compile(GLuint shader, const std::string& source, std::string& error)
    {
        const GLchar* text = source.c_str();
        glShaderSource(shader, 1, &text, nullptr);
        glCompileShader(shader);
        GLint compiled = GL_FALSE;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
        if (compiled == GL_FALSE)
        {
            char log[1024]{};
            glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
            error = log;
            return false;
        }
        return true;
    }

    void Renderer::DeleteFramebuffer()
    {
        DeleteCubeReflectionFbo();
        DeleteReflectionFbo();
        if (depthBuffer_ != 0)
        {
            glDeleteRenderbuffers(1, &depthBuffer_);
            depthBuffer_ = 0;
        }
        if (colorTexture_ != 0)
        {
            glDeleteTextures(1, &colorTexture_);
            colorTexture_ = 0;
        }
        if (framebuffer_ != 0)
        {
            glDeleteFramebuffers(1, &framebuffer_);
            framebuffer_ = 0;
        }
        width_ = 0;
        height_ = 0;
    }

    void Renderer::DeleteReflectionFbo()
    {
        if (reflectionDepthBuffer_ != 0)
        {
            glDeleteRenderbuffers(1, &reflectionDepthBuffer_);
            reflectionDepthBuffer_ = 0;
        }
        if (reflectionTexture_ != 0)
        {
            glDeleteTextures(1, &reflectionTexture_);
            reflectionTexture_ = 0;
        }
        if (reflectionFramebuffer_ != 0)
        {
            glDeleteFramebuffers(1, &reflectionFramebuffer_);
            reflectionFramebuffer_ = 0;
        }
    }

    void Renderer::DeleteCubeReflectionFbo()
    {
        if (cubeReflectionDepthBuffer_ != 0)
        {
            glDeleteRenderbuffers(1, &cubeReflectionDepthBuffer_);
            cubeReflectionDepthBuffer_ = 0;
        }
        if (cubeReflectionTexture_ != 0)
        {
            glDeleteTextures(1, &cubeReflectionTexture_);
            cubeReflectionTexture_ = 0;
        }
        if (cubeReflectionFramebuffer_ != 0)
        {
            glDeleteFramebuffers(1, &cubeReflectionFramebuffer_);
            cubeReflectionFramebuffer_ = 0;
        }
    }

    void Renderer::DeleteMesh(Mesh& mesh)
    {
        if (mesh.ebo != 0)
        {
            glDeleteBuffers(1, &mesh.ebo);
        }
        if (mesh.vbo != 0)
        {
            glDeleteBuffers(1, &mesh.vbo);
        }
        if (mesh.vao != 0)
        {
            glDeleteVertexArrays(1, &mesh.vao);
        }
        mesh = {};
    }
}
