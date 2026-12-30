#include "Renderer.h"

#include <algorithm>
#include <cstddef>
#include <cmath>
#include <limits>
#include <vector>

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

        constexpr char kVertexShader[] = R"(
#version 450 core
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProjection;
out vec3 vNormal;
out vec3 vWorldPosition;
void main()
{
    vec4 worldPosition = uModel * vec4(aPosition, 1.0);
    vWorldPosition = worldPosition.xyz;
    vNormal = mat3(transpose(inverse(uModel))) * aNormal;
    gl_Position = uProjection * uView * worldPosition;
}
)";

        constexpr char kFragmentShader[] = R"(
#version 450 core
in vec3 vNormal;
in vec3 vWorldPosition;
uniform mat4 uInverseModel;
uniform mat4 uInversePattern;
uniform bool uPlane;
uniform int uPatternType;
uniform vec3 uPatternA;
uniform vec3 uPatternB;
uniform float uGradientOffset;
uniform float uGradientRepeats;
uniform mat4 uGradientTransform;
uniform vec4 uPerlin;
uniform vec3 uColor;
uniform bool uSelected;
uniform bool uGrid;
uniform vec3 uLight;
uniform vec3 uIntensity;
uniform vec3 uEye;
uniform vec4 uMaterial;
uniform vec4 uPbr;
uniform mat4 uReflectionViewProjection;
uniform sampler2D uReflectionTexture;
uniform bool uReflectionEnabled;
uniform bool uReflectionPass;
uniform float uReflective;
uniform vec4 uClipPlane;
uniform bool uClipEnabled;
uniform samplerCube uCubeReflectionTexture;
uniform bool uCubeReflectionEnabled;
out vec4 outColor;

float perlinFade(float t)
{
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}
const int p[256] = int[256](151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,
        140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,247,120,234,75,0,26,197,
        62,94,252,219,203,117,35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,
        168,68,175,74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,
        133,230,220,105,92,41,55,46,245,40,244,102,143,54,65,25,63,161,1,216,80,73,
        209,76,132,187,208,89,18,169,200,196,135,130,116,188,159,86,164,100,109,198,
        173,186,3,64,52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,207,
        206,59,227,47,16,58,17,182,189,28,42,223,183,170,213,119,248,152,2,44,154,
        163,70,221,153,101,155,167,43,172,9,129,22,39,253,19,98,108,110,79,113,224,
        232,178,185,112,104,218,246,97,228,251,34,242,193,238,210,144,12,191,179,
        162,241,81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,184,84,
        204,176,115,121,50,45,127,4,150,254,138,236,205,93,222,114,67,29,24,72,243,
        141,128,195,78,66,215,61,156,180);
int perlinPerm(int i)
{
    return p[(i % 256 + 256) % 256];
}
float perlinGradient(int h, vec3 d)
{
    int n = h & 15;
    float u = n < 8 ? d.x : d.y;
    float v = n < 4 ? d.y : (n == 12 || n == 14 ? d.x : d.z);
    return ((n & 1) != 0 ? -u : u) + ((n & 2) != 0 ? -v : v);
}
float perlinNoise(vec3 p)
{
    ivec3 cell = ivec3(floor(p));
    vec3 d = fract(p);
    vec3 f = vec3(perlinFade(d.x), perlinFade(d.y), perlinFade(d.z));
    float value[2][2][2];
    for (int z = 0; z < 2; ++z)
    {
        for (int y = 0; y < 2; ++y)
        {
            for (int x = 0; x < 2; ++x)
            {
                int h = perlinPerm(perlinPerm(perlinPerm(cell.x + x) + cell.y + y) + cell.z + z);
                value[x][y][z] = perlinGradient(h, d - vec3(x, y, z));
            }
        }
    }
    float x00 = mix(value[0][0][0], value[1][0][0], f.x);
    float x10 = mix(value[0][1][0], value[1][1][0], f.x);
    float x01 = mix(value[0][0][1], value[1][0][1], f.x);
    float x11 = mix(value[0][1][1], value[1][1][1], f.x);
    return mix(mix(x00, x10, f.y), mix(x01, x11, f.y), f.z);
}
vec3 perlinPoint(vec3 point)
{
    if (uPerlin.x < 0.5 || uPerlin.y == 0.0)
    {
        return point;
    }
    vec3 samplePoint = point * uPerlin.z;
    return point + vec3(perlinNoise(samplePoint),
        perlinNoise(samplePoint + vec3(0.0, 0.0, 151.0)),
        perlinNoise(samplePoint + vec3(0.0, 0.0, 160.0))) * uPerlin.y;
}

vec3 patternColor()
{
    vec3 objectPoint = (uInverseModel * vec4(vWorldPosition, 1.0)).xyz;
    if (uPlane)
    {
        objectPoint.y = 0.0;
    }
    vec3 point = (uInversePattern * vec4(objectPoint, 1.0)).xyz;
    if (uPlane)
    {
        point.y = 0.0;
    }
    point = perlinPoint(point);
    if (uPatternType == 1)
    {
        return mod(floor(point.x), 2.0) == 0.0 ? uPatternA : uPatternB;
    }
    if (uPatternType == 2)
    {
        vec4 gradientPoint = uGradientTransform
            * vec4(objectPoint + vec3(uGradientOffset, 0.0, 0.0), 1.0);
        gradientPoint.xyz = perlinPoint(gradientPoint.xyz);
        return mix(uPatternA, uPatternB, fract(gradientPoint.x * uGradientRepeats));
    }
    if (uPatternType == 3)
    {
        float radius = length(point.xz);
        return mod(floor(radius), 2.0) == 0.0 ? uPatternA : uPatternB;
    }

    float cell = floor(point.x) + floor(point.y) + floor(point.z);
    return mod(cell, 2.0) == 0.0 ? uPatternA : uPatternB;
}

vec3 gridColor()
{
    vec2 p = vWorldPosition.xz;
    vec2 pixel = max(fwidth(p), vec2(0.0001));
    vec2 edge = abs(fract(p + 0.5) - 0.5) / pixel;
    float line = 1.0 - smoothstep(0.0, 1.0, min(edge.x, edge.y));
    vec3 grid = vec3(0.24, 0.29, 0.35) * line;
    grid = mix(grid, vec3(0.65, 0.26, 0.24), 1.0 - smoothstep(0.0, 1.4, abs(p.y) / pixel.y));
    grid = mix(grid, vec3(0.23, 0.43, 0.78), 1.0 - smoothstep(0.0, 1.4, abs(p.x) / pixel.x));
    float fade = 1.0 - smoothstep(4.0, 28.0, distance(uEye, vWorldPosition));
    return mix(uColor, grid, line * fade * 0.58);
}

vec3 fresnelSchlick(float viewDotHalf, vec3 f0)
{
    return f0 + (vec3(1.0) - f0) * pow(1.0 - viewDotHalf, 5.0);
}

vec3 pbrColor(vec3 baseColor, vec3 normal, vec3 eye, vec3 light)
{
    const float pi = 3.14159265358979323846;
    const float metallic = clamp(uPbr.y, 0.0, 1.0);
    const float roughness = clamp(uPbr.z, 0.04, 1.0);
    const float normalDotView = max(dot(normal, eye), 0.0);
    const float normalDotLight = max(dot(normal, light), 0.0);
    if (normalDotLight <= 0.0)
    {
        return baseColor * uMaterial.x;
    }

    const vec3 halfVector = normalize(eye + light);
    const float normalDotHalf = max(dot(normal, halfVector), 0.0);
    const float viewDotHalf = max(dot(eye, halfVector), 0.0);
    const vec3 f0 = mix(vec3(0.04), baseColor, metallic);
    const vec3 fresnel = fresnelSchlick(viewDotHalf, f0);
    const vec3 diffuseWeight = (vec3(1.0) - fresnel) * (1.0 - metallic);
    const vec3 diffuse = diffuseWeight * baseColor / pi;
    const float alpha = roughness * roughness;
    const float alphaSquared = alpha * alpha;
    const float denominator = normalDotHalf * normalDotHalf
        * (alphaSquared - 1.0) + 1.0;
    const float distribution = alphaSquared / (pi * denominator * denominator);
    const float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    const float viewGeometry = normalDotView / (normalDotView * (1.0 - k) + k);
    const float lightGeometry = normalDotLight / (normalDotLight * (1.0 - k) + k);
    const vec3 specular = fresnel * distribution * viewGeometry * lightGeometry
        / max(4.0 * normalDotView * normalDotLight, 0.000001);
    return (diffuse + specular) * normalDotLight + baseColor * uMaterial.x;
}

void main()
{
    if (uClipEnabled && dot(uClipPlane, vec4(vWorldPosition, 1.0)) < -0.001)
    {
        discard;
    }

    if (uGrid)
    {
        outColor = vec4(gridColor(), 1.0);
        return;
    }

    vec3 eye = normalize(uEye - vWorldPosition);
    vec3 normal = normalize(vNormal);
    normal = faceforward(normal, -eye, normal);
    vec3 light = normalize(uLight - vWorldPosition);
    float diffuse = max(dot(normal, light), 0.0);
    float specular = max(dot(reflect(-light, normal), eye), 0.0);
    vec3 baseColor = uPatternType == 0 ? uColor : patternColor();
    vec3 color = uPbr.x > 0.5
        ? pbrColor(baseColor, normal, eye, light)
        : baseColor * (uMaterial.x + uMaterial.y * diffuse);
    if (uPbr.x <= 0.5 && diffuse > 0.0)
    {
        color += vec3(uMaterial.z * pow(specular, max(uMaterial.w, 0.001)));
    }

    // 反射纹理已包含场景光照，仅对局部光照乘灯光强度。
    color *= uIntensity;

    if (uReflectionEnabled)
    {
        vec4 reflectionPosition = uReflectionViewProjection * vec4(vWorldPosition, 1.0);
        if (reflectionPosition.w > 0.0)
        {
            vec2 reflectionUv = reflectionPosition.xy / reflectionPosition.w * 0.5 + 0.5;
            if (all(greaterThanEqual(reflectionUv, vec2(0.0)))
                && all(lessThanEqual(reflectionUv, vec2(1.0))))
            {
                color = mix(color, texture(uReflectionTexture, reflectionUv).rgb,
                    clamp(uReflective, 0.0, 1.0));
            }
        }
    }

    if (uCubeReflectionEnabled)
    {
        vec3 reflectionDirection = reflect(-eye, normal);
        color = mix(color, texture(uCubeReflectionTexture, reflectionDirection).rgb,
            clamp(uReflective, 0.0, 1.0));
    }

    if (!uReflectionPass)
    {
        color = pow(clamp(color, 0.0, 1.0), vec3(1.0 / 2.2));
    }
    if (uSelected)
    {
        float rim = 1.0 - smoothstep(0.0, 0.32, dot(eye, normal));
        color = mix(color, vec3(1.0, 0.69, 0.15), 0.27 + rim * 0.73);
    }
    outColor = vec4(color, 1.0);
}
)";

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
        if (!CreateShader(error) || !CreateMeshes())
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

        glUseProgram(program_);
        glUniform3fv(lightLocation_, 1, &scene.Light().Position().x);
        glUniform3fv(intensityLocation_, 1, &scene.Light().Intensity().x);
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
                glDepthMask(GL_FALSE);
                glDrawElements(GL_TRIANGLES, plane_.indexCount, GL_UNSIGNED_INT, nullptr);
                glDepthMask(GL_TRUE);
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
                const Mesh* mesh = nullptr;
                if (object.Type() == ObjectType::Sphere)
                {
                    mesh = &sphere_;
                }
                else if (object.Type() == ObjectType::Plane)
                {
                    mesh = &plane_;
                }
                else if (object.Type() == ObjectType::Cube)
                {
                    mesh = &cube_;
                }
                else
                {
                    auto& cached = objectMeshes_[object.Id()];
                    // 直接打开其他场景时，相同 ID 可能对应不同模型。
                    if (cached.modelPath != object.ModelPath()
                        || cached.source.lock() != object.Geometry())
                    {
                        DeleteMesh(cached);
                        cached.source = object.Geometry();
                    }

                    if (cached.vao == 0 && !CreateObjectMesh(object, cached))
                    {
                        return;
                    }
                    mesh = &cached;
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
            drawScene(glm::lookAt(reflectionEye, reflectedTarget, reflectedUp), projection,
                      reflectionEye, true, true, reflectionPlane->Id());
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
                drawScene(view, cubeProjection, cubeCenter, true, false, cubeSphere->Id());
            }
        }

        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
        glViewport(0, 0, width_, height_);
        glClearColor(background.r, background.g, background.b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, reflectionTexture_);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_CUBE_MAP, cubeReflectionTexture_);
        drawScene(camera.View(), projection, camera.Position(), false, false, 0);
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
        const GLuint vertexShader = glCreateShader(GL_VERTEX_SHADER);
        const GLuint fragmentShader = glCreateShader(GL_FRAGMENT_SHADER);
        if (!Compile(vertexShader, kVertexShader, error) || !Compile(fragmentShader, kFragmentShader, error))
        {
            glDeleteShader(vertexShader);
            glDeleteShader(fragmentShader);
            return false;
        }

        program_ = glCreateProgram();
        glAttachShader(program_, vertexShader);
        glAttachShader(program_, fragmentShader);
        glLinkProgram(program_);
        glDeleteShader(vertexShader);
        glDeleteShader(fragmentShader);

        GLint linked = GL_FALSE;
        glGetProgramiv(program_, GL_LINK_STATUS, &linked);
        if (linked == GL_FALSE)
        {
            char log[1024]{};
            glGetProgramInfoLog(program_, sizeof(log), nullptr, log);
            error = log;
            return false;
        }

        modelLocation_ = glGetUniformLocation(program_, "uModel");
        viewLocation_ = glGetUniformLocation(program_, "uView");
        projectionLocation_ = glGetUniformLocation(program_, "uProjection");
        colorLocation_ = glGetUniformLocation(program_, "uColor");
        inverseModelLocation_ = glGetUniformLocation(program_, "uInverseModel");
        inversePatternLocation_ = glGetUniformLocation(program_, "uInversePattern");
        planeLocation_ = glGetUniformLocation(program_, "uPlane");
        patternTypeLocation_ = glGetUniformLocation(program_, "uPatternType");
        patternALocation_ = glGetUniformLocation(program_, "uPatternA");
        patternBLocation_ = glGetUniformLocation(program_, "uPatternB");
        gradientOffsetLocation_ = glGetUniformLocation(program_, "uGradientOffset");
        gradientRepeatsLocation_ = glGetUniformLocation(program_, "uGradientRepeats");
        gradientTransformLocation_ = glGetUniformLocation(program_, "uGradientTransform");
        perlinLocation_ = glGetUniformLocation(program_, "uPerlin");
        selectedLocation_ = glGetUniformLocation(program_, "uSelected");
        lightLocation_ = glGetUniformLocation(program_, "uLight");
        intensityLocation_ = glGetUniformLocation(program_, "uIntensity");
        eyeLocation_ = glGetUniformLocation(program_, "uEye");
        materialLocation_ = glGetUniformLocation(program_, "uMaterial");
        pbrLocation_ = glGetUniformLocation(program_, "uPbr");
        gridLocation_ = glGetUniformLocation(program_, "uGrid");
        reflectionViewProjectionLocation_ = glGetUniformLocation(program_, "uReflectionViewProjection");
        reflectionEnabledLocation_ = glGetUniformLocation(program_, "uReflectionEnabled");
        reflectionPassLocation_ = glGetUniformLocation(program_, "uReflectionPass");
        reflectionTextureLocation_ = glGetUniformLocation(program_, "uReflectionTexture");
        reflectiveLocation_ = glGetUniformLocation(program_, "uReflective");
        clipPlaneLocation_ = glGetUniformLocation(program_, "uClipPlane");
        clipEnabledLocation_ = glGetUniformLocation(program_, "uClipEnabled");
        cubeReflectionEnabledLocation_ = glGetUniformLocation(program_, "uCubeReflectionEnabled");
        cubeReflectionTextureLocation_ = glGetUniformLocation(program_, "uCubeReflectionTexture");
        return true;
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

    bool Renderer::Compile(GLuint shader, const char* source, std::string& error)
    {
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
