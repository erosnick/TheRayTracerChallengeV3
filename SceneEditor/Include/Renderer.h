#pragma once

#include <cstdint>
#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>

#include <glad/gl.h>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include "SceneTypes.h"
#include "Environment.h"

namespace scene_editor
{
    class Renderer
    {
    public:
        bool Init(std::string& error);
        void Shutdown();
        void Resize(int width, int height);
        void Render(const Scene& scene, const Camera& camera);
        GLuint Texture() const;
        bool Pick(const Scene& scene, const Camera& camera, const glm::vec2& mouse, const glm::vec2& origin, const glm::vec2& size, std::uint64_t& id) const;

    private:
        struct Vertex
        {
            glm::vec3 position;
            glm::vec3 normal;
        };

        struct Mesh
        {
            std::string modelPath;
            std::weak_ptr<const model::Part> source;
            GLuint vao = 0;
            GLuint vbo = 0;
            GLuint ebo = 0;
            GLsizei indexCount = 0;
        };

        bool CreateShader(std::string& error);
        bool CreateShadowShader(std::string& error);
        bool CreateShadowMap(std::string& error);
        void RenderShadows(const Scene& scene);
        bool UploadIbl(const Environment& environment);
        void DrawSky(const glm::mat4& view, const glm::mat4& projection,
                     const glm::vec3& eye);
        Mesh* MeshFor(const SceneObject& object);
        bool CreateMeshes();
        bool CreateObjectMesh(const SceneObject& object, Mesh& mesh);
        bool CreateFramebuffer(int width, int height, std::string& error);
        bool Compile(GLuint shader, const std::string& source, std::string& error);
        void DeleteFramebuffer();
        void DeleteReflectionFbo();
        void DeleteCubeReflectionFbo();
        void DeleteMesh(Mesh& mesh);

        GLuint program_ = 0;
        GLuint shadowProgram_ = 0;
        GLuint shadowTexture_ = 0;
        GLuint shadowFramebuffer_ = 0;
        std::array<GLuint, kIblTextures> iblTextures_{};
        std::shared_ptr<const IblData> iblData_;
        GLint iblDataLocation_ = -1;
        GLint iblRotationLocation_ = -1;
        std::array<GLint, kIblTextures> iblMapLocations_{};
        GLint skyPassLocation_ = -1;
        GLint inverseViewProjectionLocation_ = -1;
        float shadowFar_ = 1.0f;
        glm::mat4 directionalShadow_{1.0f};
        std::optional<Scene::Snapshot> shadowScene_;
        std::filesystem::file_time_type shadowStamp_{};
        GLint shadowEnabledLocation_ = -1;
        GLint shadowMapLocation_ = -1;
        GLint shadowFarLocation_ = -1;
        GLint shadowTexelLocation_ = -1;
        GLint shadowNearLocation_ = -1;
        std::filesystem::file_time_type vertexStamp_{};
        std::filesystem::file_time_type fragmentStamp_{};
        GLint modelLocation_ = -1;
        GLint viewLocation_ = -1;
        GLint projectionLocation_ = -1;
        GLint colorLocation_ = -1;
        GLint inverseModelLocation_ = -1;
        GLint inversePatternLocation_ = -1;
        GLint planeLocation_ = -1;
        GLint patternTypeLocation_ = -1;
        GLint patternALocation_ = -1;
        GLint patternBLocation_ = -1;
        GLint gradientOffsetLocation_ = -1;
        GLint gradientRepeatsLocation_ = -1;
        GLint gradientTransformLocation_ = -1;
        GLint perlinLocation_ = -1;
        GLint selectedLocation_ = -1;
        GLint lightLocation_ = -1;
        GLint intensityLocation_ = -1;
        GLint lightDirectionLocation_ = -1;
        GLint lightTypeLocation_ = -1;
        GLint innerConeLocation_ = -1;
        GLint directionalShadowLocation_ = -1;
        GLint eyeLocation_ = -1;
        GLint materialLocation_ = -1;
        GLint pbrLocation_ = -1;
        GLint gridLocation_ = -1;
        GLint reflectionViewProjectionLocation_ = -1;
        GLint reflectionEnabledLocation_ = -1;
        GLint reflectionPassLocation_ = -1;
        GLint reflectionTextureLocation_ = -1;
        GLint reflectiveLocation_ = -1;
        GLint clipPlaneLocation_ = -1;
        GLint clipEnabledLocation_ = -1;
        GLint cubeReflectionEnabledLocation_ = -1;
        GLint cubeReflectionTextureLocation_ = -1;
        Mesh sphere_;
        Mesh plane_;
        Mesh cube_;
        std::unordered_map<std::uint64_t, Mesh> objectMeshes_;
        GLuint colorTexture_ = 0;
        GLuint depthBuffer_ = 0;
        GLuint framebuffer_ = 0;
        GLuint reflectionTexture_ = 0;
        GLuint reflectionDepthBuffer_ = 0;
        GLuint reflectionFramebuffer_ = 0;
        GLuint cubeReflectionTexture_ = 0;
        GLuint cubeReflectionDepthBuffer_ = 0;
        GLuint cubeReflectionFramebuffer_ = 0;
        int width_ = 0;
        int height_ = 0;
    };
}
