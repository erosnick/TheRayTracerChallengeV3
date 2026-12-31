#include "Include/Rhi.h"
#include "Include/SceneYaml.h"
#include "Include/ShaderFiles.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#define NOMINMAX
#include <Windows.h>
#include <glad/gl.h>
#include <GLFW/glfw3.h>

namespace
{
struct Options
{
    std::filesystem::path scene = "scene.yaml";
    std::filesystem::path output;
    scene_editor::RenderBackend backend = scene_editor::RenderBackend::OpenGL;
    bool rayTrace = false;
};

bool Parse(int argc, char** argv, Options& options)
{
    for (int index = 1; index < argc; ++index)
    {
        const std::string argument = argv[index];
        if (argument == "--scene" && index + 1 < argc)
        {
            options.scene = argv[++index];
        }
        else if (argument == "--output" && index + 1 < argc)
        {
            options.output = argv[++index];
        }
        else if (argument == "--path" && index + 1 < argc)
        {
            const std::string path = argv[++index];
            if (path == "ray")
            {
                options.rayTrace = true;
            }
            else if (path != "raster")
            {
                return false;
            }
        }
        else if (argument == "--backend" && index + 1 < argc)
        {
            const std::string backend = argv[++index];
            if (backend == "gl")
            {
                options.backend = scene_editor::RenderBackend::OpenGL;
            }
            else if (backend == "dx12")
            {
                options.backend = scene_editor::RenderBackend::Dx12Raster;
            }
            else if (backend == "dxr")
            {
                options.backend = scene_editor::RenderBackend::Dx12RayTracing;
            }
            else if (backend == "vk")
            {
                options.backend = scene_editor::RenderBackend::VulkanCompute;
            }
            else if (backend == "vkrt")
            {
                options.backend = scene_editor::RenderBackend::VulkanRayTracing;
            }
            else
            {
                return false;
            }
        }
        else
        {
            return false;
        }
    }
    return true;
}

bool SavePpm(const std::filesystem::path& path, GLuint texture, int width, int height)
{
    std::vector<std::uint8_t> pixels(std::size_t(width) * height * 4);
    glBindTexture(GL_TEXTURE_2D, texture);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    std::ofstream output(path, std::ios::binary);
    if (!output)
    {
        return false;
    }
    output << "P6\n" << width << ' ' << height << "\n255\n";
    for (int y = height - 1; y >= 0; --y)
    {
        for (int x = 0; x < width; ++x)
        {
            const auto offset = (std::size_t(y) * width + x) * 4;
            output.write(reinterpret_cast<const char*>(pixels.data() + offset), 3);
        }
    }
    return output.good();
}

bool MakeProgram(GLuint& program, std::string& error)
{
    std::string vertexSource;
    std::string fragmentSource;
    std::filesystem::file_time_type stamp;
    if (!scene_editor::shader_files::Read(L"OpenGL/Present.vert", vertexSource, stamp, error)
        || !scene_editor::shader_files::Read(L"OpenGL/Present.frag", fragmentSource, stamp, error))
    {
        return false;
    }
    const auto compile = [&](GLenum type, const std::string& source, GLuint& shader)
    {
        shader = glCreateShader(type);
        const char* text = source.c_str();
        glShaderSource(shader, 1, &text, nullptr);
        glCompileShader(shader);
        GLint compiled = GL_FALSE;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
        if (compiled == GL_TRUE)
        {
            return true;
        }
        GLint length = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
        error.resize(static_cast<std::size_t>(std::max(length, 1)));
        glGetShaderInfoLog(shader, length, nullptr, error.data());
        return false;
    };
    GLuint vertex = 0;
    GLuint fragment = 0;
    if (!compile(GL_VERTEX_SHADER, vertexSource, vertex)
        || !compile(GL_FRAGMENT_SHADER, fragmentSource, fragment))
    {
        glDeleteShader(vertex);
        glDeleteShader(fragment);
        return false;
    }
    program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glLinkProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked == GL_TRUE)
    {
        return true;
    }
    GLint length = 0;
    glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
    error.resize(static_cast<std::size_t>(std::max(length, 1)));
    glGetProgramInfoLog(program, length, nullptr, error.data());
    glDeleteProgram(program);
    program = 0;
    return false;
}

void Present(GLuint program, GLuint vao, GLuint texture, int width, int height)
{
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glUseProgram(program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
}

void Key(GLFWwindow* window, int key, int, int action, int)
{
    if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS)
    {
        glfwSetWindowShouldClose(window, GLFW_TRUE);
    }
}

int Run(const Options& options)
{
    auto scenePath = options.scene;
    if (!std::filesystem::exists(scenePath))
    {
        std::wstring executable(32768, L'\0');
        const DWORD length = GetModuleFileNameW(nullptr, executable.data(),
            static_cast<DWORD>(executable.size()));
        if (length == 0 || length >= executable.size())
        {
            std::cerr << "Cannot resolve the Runtime executable path\n";
            return 1;
        }
        executable.resize(length);
        scenePath = std::filesystem::path(executable).parent_path() / scenePath;
    }

    scene_editor::Scene scene;
    scene_editor::Camera camera;
    std::string error;
    if (!scene_editor::SceneYaml::Load(scenePath, scene, camera, error))
    {
        std::cerr << error << '\n';
        return 1;
    }
    if (glfwInit() != GLFW_TRUE)
    {
        std::cerr << "GLFW initialization failed\n";
        return 1;
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window = glfwCreateWindow(camera.Resolution().x,
        camera.Resolution().y, "Scene Runtime", nullptr, nullptr);
    if (!window)
    {
        glfwTerminate();
        std::cerr << "Runtime window creation failed\n";
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSetKeyCallback(window, Key);
    glfwSwapInterval(1);
    if (!gladLoadGL(reinterpret_cast<GLADloadfunc>(glfwGetProcAddress)))
    {
        glfwDestroyWindow(window);
        glfwTerminate();
        std::cerr << "OpenGL function loading failed\n";
        return 1;
    }

    auto renderer = options.rayTrace ? scene_editor::CreateRayBackend(options.backend)
        : scene_editor::CreateRasterBackend(options.backend);
    if (!renderer->Init(error))
    {
        std::cerr << error << '\n';
        renderer->Shutdown();
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }
    GLuint program = 0;
    GLuint vao = 0;
    if (!MakeProgram(program, error))
    {
        std::cerr << error << '\n';
        renderer->Shutdown();
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }
    glGenVertexArrays(1, &vao);
    int width = camera.Resolution().x;
    int height = camera.Resolution().y;
    renderer->Resize(width, height);

    if (!options.output.empty())
    {
        renderer->Render(scene, camera);
        const bool saved = SavePpm(options.output,
            static_cast<GLuint>(renderer->Texture()), width, height);
        renderer->Shutdown();
        glDeleteVertexArrays(1, &vao);
        glDeleteProgram(program);
        glfwDestroyWindow(window);
        glfwTerminate();
        return saved ? 0 : 1;
    }

    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();
        int nextWidth = 0;
        int nextHeight = 0;
        glfwGetFramebufferSize(window, &nextWidth, &nextHeight);
        if (nextWidth <= 0 || nextHeight <= 0)
        {
            continue;
        }
        if (nextWidth != width || nextHeight != height)
        {
            width = nextWidth;
            height = nextHeight;
            renderer->Resize(width, height);
        }
        renderer->Render(scene, camera);
        Present(program, vao, static_cast<GLuint>(renderer->Texture()), width, height);
        glfwSwapBuffers(window);
    }

    renderer->Shutdown();
    glDeleteVertexArrays(1, &vao);
    glDeleteProgram(program);
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
}

int main(int argc, char** argv)
{
    Options options;
    if (!Parse(argc, argv, options))
    {
        std::cerr << "Usage: SceneRuntime --scene file.yaml [--backend gl|dx12|dxr|vk|vkrt] "
            "[--path raster|ray] [--output image.ppm]\n";
        return 1;
    }
    return Run(options);
}
