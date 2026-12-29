#include "ComputeRenderer.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

namespace scene_editor
{
    namespace
    {
        constexpr GLuint kObjectBinding = 0;
        constexpr GLuint kImageBinding = 0;
        constexpr int kSphere = 0;
        constexpr int kPlane = 1;
        constexpr float kSphereHalfExtent = 1.0f;
        constexpr float kPlaneHalfExtent = 0.5f;
        constexpr char kComputeSource[] = R"(
#version 450 core
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(rgba8, binding = 0) writeonly uniform image2D uOutput;

struct ObjectData
{
    mat4 inverseModel;
    mat4 normalModel;
    mat4 inversePattern;
    mat4 gradientTransform;
    vec4 color;
    vec4 material;
    vec4 patternA;
    vec4 patternB;
    vec4 gradient;
    ivec4 type;
};

layout(std430, binding = 0) readonly buffer SceneObjects
{
    ObjectData objects[];
};

uniform ivec2 uResolution;
uniform vec3 uCameraPosition;
uniform vec3 uForward;
uniform vec3 uRight;
uniform vec3 uUp;
uniform float uHalfWidth;
uniform float uHalfHeight;
uniform vec3 uLightPosition;
uniform vec3 uLightIntensity;
uniform vec3 uBackgroundColor;
uniform int uObjectCount;

const int kSphere = 0;
const int kPlane = 1;
const int kStripe = 1;
const int kGradient = 2;
const int kRing = 3;
const int kCheckers = 4;
const float kRayEpsilon = 0.0001;
const float kGamma = 2.2;

struct Hit
{
    float distance;
    vec3 position;
    vec3 normal;
    int objectIndex;
};

vec3 patternAt(ObjectData object, vec3 worldPosition)
{
    vec3 objectPosition = (object.inverseModel * vec4(worldPosition, 1.0)).xyz;
    if (object.type.x == kPlane)
    {
        // Reconstructed plane hits can cross y=0 by a few ulps and flip checker parity.
        objectPosition.y = 0.0;
    }
    vec3 point = (object.inversePattern * vec4(objectPosition, 1.0)).xyz;
    if (object.type.y == kStripe)
    {
        return mod(floor(point.x), 2.0) == 0.0 ? object.patternA.rgb : object.patternB.rgb;
    }
    if (object.type.y == kGradient)
    {
        vec3 objectPoint = (object.inverseModel * vec4(worldPosition, 1.0)).xyz;
        vec4 gradientPoint = object.gradientTransform
            * vec4(objectPoint + vec3(object.gradient.x, 0.0, 0.0), 1.0);
        return mix(object.patternA.rgb, object.patternB.rgb,
            fract(gradientPoint.x * object.gradient.y));
    }
    if (object.type.y == kRing)
    {
        float radius = length(point.xz);
        return mod(floor(radius), 2.0) == 0.0 ? object.patternA.rgb : object.patternB.rgb;
    }
    float cell = floor(point.x) + floor(point.y) + floor(point.z);
    return mod(cell, 2.0) == 0.0 ? object.patternA.rgb : object.patternB.rgb;
}

bool findHit(vec3 origin, vec3 direction, float maxDistance, out Hit closest)
{
    bool found = false;
    closest.distance = maxDistance;
    closest.objectIndex = -1;

    for (int i = 0; i < uObjectCount; ++i)
    {
        ObjectData object = objects[i];
        vec3 localOrigin = (object.inverseModel * vec4(origin, 1.0)).xyz;
        vec3 localDirection = (object.inverseModel * vec4(direction, 0.0)).xyz;
        float distance = -1.0;
        vec3 localNormal = vec3(0.0, 1.0, 0.0);

        if (object.type.x == kSphere)
        {
            float a = dot(localDirection, localDirection);
            float halfB = dot(localOrigin, localDirection);
            float c = dot(localOrigin, localOrigin) - 1.0;
            float discriminant = halfB * halfB - a * c;
            if (a > 0.0 && discriminant >= 0.0)
            {
                float root = sqrt(discriminant);
                float nearDistance = (-halfB - root) / a;
                float farDistance = (-halfB + root) / a;
                distance = nearDistance > kRayEpsilon ? nearDistance : farDistance;
                vec3 localPosition = localOrigin + localDirection * distance;
                localNormal = normalize(localPosition);
            }
        }
        else if (object.type.x == kPlane && abs(localDirection.y) > kRayEpsilon)
        {
            distance = -localOrigin.y / localDirection.y;
            vec3 localPosition = localOrigin + localDirection * distance;
            if (abs(localPosition.x) > 0.5 || abs(localPosition.z) > 0.5)
            {
                distance = -1.0;
            }
        }

        if (distance <= kRayEpsilon || distance >= closest.distance)
        {
            continue;
        }

        closest.distance = distance;
        closest.position = origin + direction * distance;
        closest.normal = normalize(mat3(object.normalModel) * localNormal);
        if (dot(closest.normal, direction) > 0.0)
        {
            closest.normal = -closest.normal;
        }
        closest.objectIndex = i;
        found = true;
    }

    return found;
}

vec3 shade(Hit hit, vec3 rayDirection)
{
    ObjectData object = objects[hit.objectIndex];
    vec3 baseColor = object.type.y == 0 ? object.color.rgb : patternAt(object, hit.position);
    vec3 effectiveColor = baseColor * uLightIntensity;
    vec3 color = effectiveColor * object.material.x;
    vec3 toLight = uLightPosition - hit.position;
    float lightDistance = length(toLight);
    if (lightDistance <= kRayEpsilon)
    {
        return color;
    }

    vec3 lightDirection = toLight / lightDistance;
    float diffuseFactor = dot(hit.normal, lightDirection);
    if (diffuseFactor <= 0.0)
    {
        return color;
    }

    Hit blocker;
    if (findHit(hit.position + hit.normal * kRayEpsilon, lightDirection, lightDistance, blocker))
    {
        return color;
    }

    color += effectiveColor * object.material.y * diffuseFactor;
    vec3 eye = -rayDirection;
    vec3 reflectedLight = reflect(-lightDirection, hit.normal);
    float specularFactor = pow(max(dot(reflectedLight, eye), 0.0), max(object.material.w, 0.001));
    color += uLightIntensity * object.material.z * specularFactor;
    return color;
}

void main()
{
    ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(pixel, uResolution)))
    {
        return;
    }

    vec2 screen = (vec2(pixel) + 0.5) / vec2(uResolution) * 2.0 - 1.0;
    vec3 direction = normalize(uForward
        + uRight * screen.x * uHalfWidth
        + uUp * screen.y * uHalfHeight);
    Hit hit;
    bool found = findHit(uCameraPosition, direction, 1e30, hit);
    vec3 color = found ? shade(hit, direction) : uBackgroundColor;
    if (found)
    {
        color = pow(clamp(color, 0.0, 1.0), vec3(1.0 / kGamma));
    }
    imageStore(uOutput, pixel, vec4(color, 1.0));
}
)";
    }

    bool ComputeRenderer::Init(std::string& error)
    {
        if (!CreateProgram(error))
        {
            Shutdown();
            return false;
        }

        glGenBuffers(1, &objectBuffer_);
        return true;
    }

    void ComputeRenderer::Shutdown()
    {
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
        if (program_ == 0 || output_ == 0 || width_ <= 0 || height_ <= 0)
        {
            return;
        }

        std::vector<GpuObject> objects;
        objects.reserve(scene.Objects().size());
        for (const auto& object : scene.Objects())
        {
            glm::mat4 model = object.GetTransform().Matrix();
            if (object.Type() == ObjectType::Sphere)
            {
                model = glm::scale(model, glm::vec3(object.Radius()));
            }
            else
            {
                const auto size = object.PlaneSize();
                model = glm::scale(model, glm::vec3(size.x, 1.0f, size.y));
            }

            const auto& material = object.Material();
            objects.push_back({
                glm::inverse(model),
                glm::transpose(glm::inverse(model)),
                glm::inverse(object.Material().Pattern().GetTransform().Matrix()),
                object.Material().Pattern().GetTransform().Matrix(),
                glm::vec4(material.Color(), 1.0f),
                glm::vec4(material.Ambient(), material.Diffuse(), material.Specular(), material.Shininess()),
                glm::vec4(material.Pattern().A(), 1.0f),
                glm::vec4(material.Pattern().B(), 1.0f),
                glm::vec4(object.Type() == ObjectType::Sphere ? kSphereHalfExtent : kPlaneHalfExtent,
                    std::abs(object.GetTransform().Scale().x), 0.0f, 0.0f),
                glm::ivec4(object.Type() == ObjectType::Sphere ? kSphere : kPlane,
                    material.Pattern().Enabled() ? static_cast<int>(material.Pattern().Type()) + 1 : 0,
                    0, 0)
            });
        }

        glBindBuffer(GL_SHADER_STORAGE_BUFFER, objectBuffer_);
        const auto bytes = static_cast<GLsizeiptr>(objects.size() * sizeof(GpuObject));
        glBufferData(GL_SHADER_STORAGE_BUFFER, bytes, objects.empty() ? nullptr : objects.data(), GL_DYNAMIC_DRAW);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, kObjectBinding, objectBuffer_);

        const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
        const float halfView = std::tan(glm::radians(camera.Fov()) * 0.5f);
        const float halfWidth = halfView * std::min(1.0f, aspect);
        const float halfHeight = halfView / std::max(1.0f, aspect);
        const glm::vec3 forward = glm::normalize(camera.Target() - camera.Position());
        const glm::vec3 right = glm::normalize(glm::cross(forward, camera.Up()));
        const glm::vec3 up = glm::normalize(glm::cross(right, forward));

        glUseProgram(program_);
        glUniform2i(resolutionLocation_, width_, height_);
        glUniform3fv(cameraLocation_, 1, &camera.Position().x);
        glUniform3fv(forwardLocation_, 1, &forward.x);
        glUniform3fv(rightLocation_, 1, &right.x);
        glUniform3fv(upLocation_, 1, &up.x);
        glUniform1f(halfWidthLocation_, halfWidth);
        glUniform1f(halfHeightLocation_, halfHeight);
        glUniform3fv(lightLocation_, 1, &scene.Light().Position().x);
        glUniform3fv(intensityLocation_, 1, &scene.Light().Intensity().x);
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

    GLuint ComputeRenderer::Texture() const
    {
        return output_;
    }

    bool ComputeRenderer::CreateProgram(std::string& error)
    {
        const GLuint shader = glCreateShader(GL_COMPUTE_SHADER);
        if (shader == 0 || !Compile(shader, error))
        {
            if (shader != 0)
            {
                glDeleteShader(shader);
            }
            return false;
        }

        program_ = glCreateProgram();
        glAttachShader(program_, shader);
        glLinkProgram(program_);
        glDeleteShader(shader);

        GLint linked = GL_FALSE;
        glGetProgramiv(program_, GL_LINK_STATUS, &linked);
        if (linked == GL_FALSE)
        {
            char log[1024]{};
            glGetProgramInfoLog(program_, sizeof(log), nullptr, log);
            error = log;
            return false;
        }

        glGetProgramiv(program_, GL_COMPUTE_WORK_GROUP_SIZE, workGroupSize_);

        resolutionLocation_ = glGetUniformLocation(program_, "uResolution");
        cameraLocation_ = glGetUniformLocation(program_, "uCameraPosition");
        forwardLocation_ = glGetUniformLocation(program_, "uForward");
        rightLocation_ = glGetUniformLocation(program_, "uRight");
        upLocation_ = glGetUniformLocation(program_, "uUp");
        halfWidthLocation_ = glGetUniformLocation(program_, "uHalfWidth");
        halfHeightLocation_ = glGetUniformLocation(program_, "uHalfHeight");
        lightLocation_ = glGetUniformLocation(program_, "uLightPosition");
        intensityLocation_ = glGetUniformLocation(program_, "uLightIntensity");
        backgroundLocation_ = glGetUniformLocation(program_, "uBackgroundColor");
        objectCountLocation_ = glGetUniformLocation(program_, "uObjectCount");
        return true;
    }

    bool ComputeRenderer::Compile(GLuint shader, std::string& error)
    {
        const GLchar* source = kComputeSource;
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
