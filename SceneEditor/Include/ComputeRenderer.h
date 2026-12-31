#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include <glad/gl.h>
#include <glm/mat4x4.hpp>
#include <glm/vec4.hpp>

#include "SceneTypes.h"

namespace scene_editor
{
    class ComputeRenderer
    {
    public:
        bool Init(std::string& error);
        void Shutdown();
        void Resize(int width, int height);
        void Render(const Scene& scene, const Camera& camera);
        GLuint Texture() const;

    private:
        struct alignas(16) GpuObject
        {
            glm::mat4 inverseModel;
            glm::mat4 normalModel;
            glm::mat4 inversePattern;
            glm::mat4 gradientTransform;
            glm::vec4 color;
            glm::vec4 material; // ambient, diffuse, specular, shininess
            glm::vec4 pbr; // enabled, metallic, roughness, reserved
            glm::vec4 patternA;
            glm::vec4 patternB;
            glm::vec4 gradient;
            glm::vec4 perlin;
            glm::vec4 optical;
            glm::ivec4 type;
        };

        struct alignas(16) GpuTriangle
        {
            glm::vec4 a;
            glm::vec4 b;
            glm::vec4 c;
        };

        bool CreateProgram(std::string& error);
        bool Compile(GLuint shader, const std::string& source, std::string& error);
        bool UploadIbl(const Environment& environment);

        GLuint program_ = 0;
        std::filesystem::file_time_type shaderStamp_{};
        GLuint objectBuffer_ = 0;
        GLuint triangleBuffer_ = 0;
        GLuint output_ = 0;
        GLint resolutionLocation_ = -1;
        GLint cameraLocation_ = -1;
        GLint forwardLocation_ = -1;
        GLint rightLocation_ = -1;
        GLint upLocation_ = -1;
        GLint halfWidthLocation_ = -1;
        GLint halfHeightLocation_ = -1;
        GLint lightLocation_ = -1;
        GLint intensityLocation_ = -1;
        GLint lightDirectionLocation_ = -1;
        GLint bouncesLocation_ = -1;
        GLint backgroundLocation_ = -1;
        GLint objectCountLocation_ = -1;
        GLint iblDataLocation_ = -1;
        GLint iblRotationLocation_ = -1;
        GLint iblSkyLocation_ = -1;
        GLint iblDiffuseLocation_ = -1;
        GLint iblSpecularLocation_ = -1;
        GLint iblBrdfLocation_ = -1;
        GLint workGroupSize_[3] = {1, 1, 1};
        std::array<GLuint, kIblTextures> iblTextures_{};
        std::shared_ptr<const IblData> iblData_;
        int width_ = 0;
        int height_ = 0;
    };
}
