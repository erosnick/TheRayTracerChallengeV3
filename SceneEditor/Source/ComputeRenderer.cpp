#include "ComputeRenderer.h"
#include "RenderLog.h"
#include "ShaderFiles.h"

#include <algorithm>
#include <cmath>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <glm/gtc/matrix_transform.hpp>

namespace scene_editor
{
    namespace
    {
        constexpr GLuint kObjectBinding = 0;
        constexpr GLuint kTriangleBinding = 1;
        constexpr GLuint kImageBinding = 0;
        constexpr int kSphere = 0;
        constexpr int kPlane = 1;
        constexpr int kCube = 2;
        constexpr int kMesh = 3;
        constexpr float kSphereHalfExtent = 1.0f;
        constexpr float kPlaneHalfExtent = 0.5f;

    }

    bool ComputeRenderer::Init(std::string& error)
    {
        if (!CreateProgram(error))
        {
            Shutdown();
            return false;
        }

        glGenBuffers(1, &objectBuffer_);
        glGenBuffers(1, &triangleBuffer_);
        return true;
    }

    void ComputeRenderer::Shutdown()
    {
        glDeleteTextures(kIblTextures, iblTextures_.data());
        iblTextures_.fill(0);
        iblData_.reset();
        if (output_ != 0)
        {
            glDeleteTextures(1, &output_);
            output_ = 0;
        }
        if (objectBuffer_ != 0)
        {
            glDeleteBuffers(1, &objectBuffer_);
            objectBuffer_ = 0;
        }
        if (triangleBuffer_ != 0)
        {
            glDeleteBuffers(1, &triangleBuffer_);
            triangleBuffer_ = 0;
        }
        if (program_ != 0)
        {
            glDeleteProgram(program_);
            program_ = 0;
        }
        width_ = 0;
        height_ = 0;
    }

    void ComputeRenderer::Resize(int width, int height)
    {
        if (width <= 0 || height <= 0 || (width == width_ && height == height_))
        {
            return;
        }

        if (output_ == 0)
        {
            glGenTextures(1, &output_);
        }
        glBindTexture(GL_TEXTURE_2D, output_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        width_ = width;
        height_ = height;
    }

    void ComputeRenderer::Render(const Scene& scene, const Camera& camera)
    {
#if defined(_DEBUG)
        if (shader_files::Changed(L"OpenGL/RayTrace.comp", shaderStamp_))
        {
            std::string error;
            if (!CreateProgram(error))
            {
                ReportRenderError("Compute Shader reload failed: " + error);
            }
        }
#endif
        if (program_ == 0 || output_ == 0 || width_ <= 0 || height_ <= 0)
        {
            return;
        }

        std::vector<GpuObject> objects;
        std::vector<GpuTriangle> triangles;
        objects.reserve(scene.Objects().size());
        for (const auto& object : scene.Objects())
        {
            if (!object.Visible())
            {
                continue;
            }

            glm::mat4 model = object.GetTransform().Matrix();
            if (object.Type() == ObjectType::Sphere)
            {
                model = glm::scale(model, glm::vec3(object.Radius()));
            }
            else if (object.Type() == ObjectType::Plane)
            {
                const auto size = object.PlaneSize();
                model = glm::scale(model, glm::vec3(size.x, 1.0f, size.y));
            }

            const int triangleOffset = static_cast<int>(triangles.size());
            if (object.Type() == ObjectType::Mesh)
            {
                for (std::size_t index = 0; index + 2 < object.MeshIndices().size(); index += 3)
                {
                    const auto read = [&](std::size_t offset)
                    {
                        return object.MeshPositions()[object.MeshIndices()[offset]];
                    };
                    triangles.push_back({glm::vec4(read(index), 1.0f),
                        glm::vec4(read(index + 1), 1.0f), glm::vec4(read(index + 2), 1.0f)});
                }
            }
            const int triangleCount = static_cast<int>(triangles.size()) - triangleOffset;

            const auto& material = object.Material();
            objects.push_back({
                glm::inverse(model),
                glm::transpose(glm::inverse(model)),
                glm::inverse(object.Material().Pattern().GetTransform().Matrix()),
                object.Material().Pattern().GetTransform().Matrix(),
                glm::vec4(material.Color(), 1.0f),
                glm::vec4(material.Ambient(), material.Diffuse(), material.Specular(), material.Shininess()),
                glm::vec4(material.PbrEnabled() ? 1.0f : 0.0f, material.Metallic(),
                    material.Roughness(), 0.0f),
                glm::vec4(material.Pattern().A(), 1.0f),
                glm::vec4(material.Pattern().B(), 1.0f),
                glm::vec4(object.Type() == ObjectType::Sphere ? kSphereHalfExtent
                    : object.Type() == ObjectType::Plane ? kPlaneHalfExtent : 1.0f,
                    std::abs(object.GetTransform().Scale().x), 0.0f, 0.0f),
                glm::vec4(material.Pattern().Noise().enabled() ? 1.0f : 0.0f,
                    material.Pattern().Noise().strength(), material.Pattern().Noise().frequency(), 0.0f),
                glm::vec4(material.Reflective(), material.Transparency(), material.RefractiveIndex(), 0.0f),
                glm::ivec4(object.Type() == ObjectType::Sphere ? kSphere
                    : object.Type() == ObjectType::Plane ? kPlane
                        : object.Type() == ObjectType::Cube ? kCube : kMesh,
                    material.Pattern().Enabled() ? static_cast<int>(material.Pattern().Type()) + 1 : 0,
                    triangleOffset, triangleCount)
            });
        }

        glBindBuffer(GL_SHADER_STORAGE_BUFFER, objectBuffer_);
        const auto bytes = static_cast<GLsizeiptr>(objects.size() * sizeof(GpuObject));
        glBufferData(GL_SHADER_STORAGE_BUFFER, bytes, objects.empty() ? nullptr : objects.data(), GL_DYNAMIC_DRAW);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, kObjectBinding, objectBuffer_);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, triangleBuffer_);
        glBufferData(GL_SHADER_STORAGE_BUFFER,
            static_cast<GLsizeiptr>(triangles.size() * sizeof(GpuTriangle)),
            triangles.empty() ? nullptr : triangles.data(), GL_DYNAMIC_DRAW);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, kTriangleBinding, triangleBuffer_);

        const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
        const float halfView = std::tan(glm::radians(camera.Fov()) * 0.5f);
        const float halfWidth = halfView * std::min(1.0f, aspect);
        const float halfHeight = halfView / std::max(1.0f, aspect);
        const glm::vec3 forward = glm::normalize(camera.Target() - camera.Position());
        const glm::vec3 right = glm::normalize(glm::cross(forward, camera.Up()));
        const glm::vec3 up = glm::normalize(glm::cross(right, forward));

        glUseProgram(program_);
        UploadIbl(scene.GetEnvironment());
        glUniform2i(resolutionLocation_, width_, height_);
        glUniform3fv(cameraLocation_, 1, &camera.Position().x);
        glUniform3fv(forwardLocation_, 1, &forward.x);
        glUniform3fv(rightLocation_, 1, &right.x);
        glUniform3fv(upLocation_, 1, &up.x);
        glUniform1f(halfWidthLocation_, halfWidth);
        glUniform1f(halfHeightLocation_, halfHeight);
        const auto position = scene.Light().PositionData();
        const auto intensity = scene.Light().IntensityData();
        const auto lightDirection = scene.Light().DirectionData();
        glUniform4fv(lightLocation_, 1, &position.x);
        glUniform4fv(intensityLocation_, 1, &intensity.x);
        glUniform4fv(lightDirectionLocation_, 1, &lightDirection.x);
        glUniform1i(bouncesLocation_, scene.RayBounces());
        glUniform3fv(backgroundLocation_, 1, kCornflowerBlue.data());
        glUniform1i(objectCountLocation_, static_cast<GLint>(objects.size()));

        glBindImageTexture(kImageBinding, output_, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA8);
        glDispatchCompute(
            static_cast<GLuint>((width_ + workGroupSize_[0] - 1) / workGroupSize_[0]),
            static_cast<GLuint>((height_ + workGroupSize_[1] - 1) / workGroupSize_[1]),
            1);
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
        glUseProgram(0);
    }

    bool ComputeRenderer::UploadIbl(const Environment& environment)
    {
        if (!environment.Enabled())
        {
            glUniform4f(iblDataLocation_, 0, 0, 0, 0);
            return false;
        }

        std::string error;
        const auto data = IblData::Load(environment.Path(), error);
        if (!data)
        {
            glUniform4f(iblDataLocation_, 0, 0, 0, 0);
            ReportRenderError("IBL load failed: " + error);
            return false;
        }

        if (data != iblData_)
        {
            glDeleteTextures(kIblTextures, iblTextures_.data());
            glGenTextures(kIblTextures, iblTextures_.data());
            for (int index = 0; index < kIblTextures; ++index)
            {
                const GLenum target = index == 3 ? GL_TEXTURE_2D : GL_TEXTURE_CUBE_MAP;
                glBindTexture(target, iblTextures_[index]);
                const auto& map = data->Map(index);
                for (int level = 0; level < map.Levels(); ++level)
                {
                    const int size = map.Size(level);
                    const GLenum format = index == 3 ? GL_TEXTURE_2D : GL_TEXTURE_CUBE_MAP_POSITIVE_X;
                    if (index == 3)
                    {
                        glTexImage2D(format, level, GL_RGBA32F, size, size, 0, GL_RGBA,
                            GL_FLOAT, map.Pixels(level).data());
                        continue;
                    }
                    const std::size_t facePixels = static_cast<std::size_t>(size) * size;
                    for (int face = 0; face < kIblFaces; ++face)
                    {
                        const auto* pixels = map.Pixels(level).data() + facePixels * face;
                        glTexImage2D(format + face, level, GL_RGBA32F, size, size, 0,
                            GL_RGBA, GL_FLOAT, pixels);
                    }
                }
                glTexParameteri(target, GL_TEXTURE_MIN_FILTER,
                    index == 2 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
                glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                if (index != 3)
                {
                    glTexParameteri(target, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
                }
            }
            iblData_ = data;
        }

        for (int index = 0; index < kIblTextures; ++index)
        {
            const GLenum target = index == 3 ? GL_TEXTURE_2D : GL_TEXTURE_CUBE_MAP;
            glActiveTexture(GL_TEXTURE0 + kIblFirstUnit + index);
            glBindTexture(target, iblTextures_[index]);
        }
        glActiveTexture(GL_TEXTURE0);
        glUniform4f(iblDataLocation_, 1.0f, environment.Background() ? 1.0f : 0.0f,
            environment.Intensity(), environment.Exposure());
        glUniform1f(iblRotationLocation_, environment.Rotation());
        return true;
    }

    GLuint ComputeRenderer::Texture() const
    {
        return output_;
    }

    bool ComputeRenderer::CreateProgram(std::string& error)
    {
        std::string source;
        auto stamp = shaderStamp_;
        if (!shader_files::Read(L"OpenGL/RayTrace.comp", source, stamp, error))
        {
            return false;
        }

        const GLuint shader = glCreateShader(GL_COMPUTE_SHADER);
        if (shader == 0 || !Compile(shader, source, error))
        {
            if (shader != 0)
            {
                glDeleteShader(shader);
            }
            return false;
        }

        const GLuint candidate = glCreateProgram();
        glAttachShader(candidate, shader);
        glLinkProgram(candidate);
        glDeleteShader(shader);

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

        glGetProgramiv(candidate, GL_COMPUTE_WORK_GROUP_SIZE, workGroupSize_);
        const GLuint previous = program_;
        program_ = candidate;
        shaderStamp_ = stamp;
        resolutionLocation_ = glGetUniformLocation(program_, "uResolution");
        cameraLocation_ = glGetUniformLocation(program_, "uCameraPosition");
        forwardLocation_ = glGetUniformLocation(program_, "uForward");
        rightLocation_ = glGetUniformLocation(program_, "uRight");
        upLocation_ = glGetUniformLocation(program_, "uUp");
        halfWidthLocation_ = glGetUniformLocation(program_, "uHalfWidth");
        halfHeightLocation_ = glGetUniformLocation(program_, "uHalfHeight");
        lightLocation_ = glGetUniformLocation(program_, "uLightPosition");
        intensityLocation_ = glGetUniformLocation(program_, "uLightIntensity");
        lightDirectionLocation_ = glGetUniformLocation(program_, "uLightDirection");
        bouncesLocation_ = glGetUniformLocation(program_, "uRayBounces");
        backgroundLocation_ = glGetUniformLocation(program_, "uBackgroundColor");
        objectCountLocation_ = glGetUniformLocation(program_, "uObjectCount");
        iblDataLocation_ = glGetUniformLocation(program_, "uIblData");
        iblRotationLocation_ = glGetUniformLocation(program_, "uIblRotation");
        iblSkyLocation_ = glGetUniformLocation(program_, "uIblSky");
        iblDiffuseLocation_ = glGetUniformLocation(program_, "uIblDiffuse");
        iblSpecularLocation_ = glGetUniformLocation(program_, "uIblSpecular");
        iblBrdfLocation_ = glGetUniformLocation(program_, "uIblBrdf");
        // 禁用环境后仍要分开各类采样器的纹理单元。
        glProgramUniform1i(program_, iblSkyLocation_, kIblFirstUnit);
        glProgramUniform1i(program_, iblDiffuseLocation_, kIblFirstUnit + 1);
        glProgramUniform1i(program_, iblSpecularLocation_, kIblFirstUnit + 2);
        glProgramUniform1i(program_, iblBrdfLocation_, kIblFirstUnit + 3);
        if (previous != 0)
        {
            glDeleteProgram(previous);
        }
        return true;
    }

    bool ComputeRenderer::Compile(GLuint shader, const std::string& text, std::string& error)
    {
        const GLchar* source = text.c_str();
        glShaderSource(shader, 1, &source, nullptr);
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
}
