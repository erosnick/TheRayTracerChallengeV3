#include "EditorApp.h"
#include "Rhi.h"
#include "SceneYaml.h"
#include "../Tests/VulkanRegression.h"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <vector>

#include <glad/gl.h>
#include <GLFW/glfw3.h>

namespace
{
    int RenderSmoke(scene_editor::RenderBackend backend, bool rayTrace,
        const char* outputPath, const char* scenePath)
    {
        constexpr int width = 320;
        constexpr int height = 240;
        if (glfwInit() != GLFW_TRUE)
        {
            std::cerr << "GLFW initialization failed\n";
            return 1;
        }
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        GLFWwindow* window = glfwCreateWindow(width, height, "Viewport smoke test", nullptr, nullptr);
        if (!window)
        {
            glfwTerminate();
            std::cerr << "OpenGL test context creation failed\n";
            return 1;
        }
        glfwMakeContextCurrent(window);
        if (!gladLoadGL(reinterpret_cast<GLADloadfunc>(glfwGetProcAddress)))
        {
            glfwDestroyWindow(window);
            glfwTerminate();
            std::cerr << "OpenGL function loading failed\n";
            return 1;
        }

        scene_editor::Scene scene;
        auto& sphere = scene.Add(scene_editor::ObjectType::Sphere);
        sphere.GetTransform().Position() = {-1.0f, 0.0f, 0.0f};
        sphere.Color() = {0.9f, 0.12f, 0.08f};
        auto& cube = scene.Add(scene_editor::ObjectType::Cube);
        cube.GetTransform().Position() = {1.0f, 0.0f, 0.0f};
        cube.Color() = {0.1f, 0.7f, 0.2f};
        auto& plane = scene.Add(scene_editor::ObjectType::Plane);
        plane.GetTransform().Position() = {0.0f, -1.1f, 0.0f};
        plane.Color() = {0.7f, 0.7f, 0.7f};
        scene_editor::Camera camera;
        auto renderer = !rayTrace ? scene_editor::CreateRasterBackend(backend)
            : scene_editor::CreateRayBackend(backend);
        std::string error;
        if (!renderer->Init(error))
        {
            std::cerr << error << '\n';
            renderer.reset();
            glfwDestroyWindow(window);
            glfwTerminate();
            return 1;
        }
        if (scenePath && *scenePath && !scene_editor::SceneYaml::Load(scenePath, scene, camera, error))
        {
            std::cerr << error << '\n';
            renderer->Shutdown();
            renderer.reset();
            glfwDestroyWindow(window);
            glfwTerminate();
            return 1;
        }
        renderer->Resize(width, height);
        renderer->Render(scene, camera);
        renderer->Resize(width / 2, height / 2);
        renderer->Render(scene, camera);
        renderer->Resize(width, height);
        renderer->Render(scene, camera);
        std::uint64_t pickedId = 0;
        if (!rayTrace && !scene.Objects().empty()
            && !renderer->Pick(scene, camera, {width * 0.5f, height * 0.5f},
                {0.0f, 0.0f}, {static_cast<float>(width), static_cast<float>(height)}, pickedId))
        {
            std::cerr << "Scene pick smoke test failed\n";
            renderer->Shutdown();
            renderer.reset();
            glfwDestroyWindow(window);
            glfwTerminate();
            return 1;
        }
        glFinish();

        std::vector<std::uint8_t> pixels(width * height * 4);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(renderer->Texture()));
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        glBindTexture(GL_TEXTURE_2D, 0);
        std::size_t changedPixels = 0;
        for (std::size_t index = 0; index < pixels.size(); index += 4)
        {
            if (pixels[index] != pixels[0] || pixels[index + 1] != pixels[1]
                || pixels[index + 2] != pixels[2])
            {
                ++changedPixels;
            }
        }
        bool wroteImage = true;
        if (outputPath && *outputPath)
        {
            std::ofstream output(outputPath, std::ios::binary);
            output << "P6\n" << width << ' ' << height << "\n255\n";
            for (int y = height - 1; y >= 0; --y)
            {
                for (int x = 0; x < width; ++x)
                {
                    const auto index = (y * width + x) * 4;
                    output.write(reinterpret_cast<const char*>(pixels.data() + index), 3);
                }
            }
            wroteImage = output.good();
        }
        renderer->Shutdown();
        renderer.reset();
        glfwDestroyWindow(window);
        glfwTerminate();
        std::cout << "Changed pixels: " << changedPixels << '\n';
        constexpr std::size_t minChangedPixels = 1000;
        return wroteImage && changedPixels > minChangedPixels ? 0 : 1;
    }
}

int main(int argc, char** argv)
{
    if (argc > 1)
    {
        const std::string mode = argv[1];
        if (mode == "--vulkan-regression" || mode == "--ibl-background-test")
        {
            if (argc < 3)
            {
                std::cerr << "Usage: " << mode << " output-folder\n";
                return 1;
            }
            return scene_editor::RunVulkanTests(argv[2], mode == "--ibl-background-test");
        }
        scene_editor::RenderBackend backend;
        if (mode == "--opengl-raster-smoke")
        {
            backend = scene_editor::RenderBackend::OpenGL;
        }
        else if (mode == "--opengl-compute-smoke")
        {
            backend = scene_editor::RenderBackend::OpenGL;
        }
        else if (mode == "--dx12-raster-smoke" || mode == "--dxr-smoke")
        {
            backend = scene_editor::RenderBackend::Dx12RayTracing;
        }
        else if (mode == "--vulkan-raster-smoke")
        {
            backend = scene_editor::RenderBackend::VulkanCompute;
        }
        else if (mode == "--vulkan-rt-smoke")
        {
            backend = scene_editor::RenderBackend::VulkanRayTracing;
        }
        else if (mode == "--vulkan-compute-smoke")
        {
            backend = scene_editor::RenderBackend::VulkanCompute;
        }
        else
        {
            backend = scene_editor::RenderBackend::OpenGL;
        }
        if (mode == "--opengl-raster-smoke" || mode == "--opengl-compute-smoke"
            || mode == "--vulkan-raster-smoke" || mode == "--vulkan-compute-smoke"
            || mode == "--vulkan-rt-smoke" || mode == "--dx12-raster-smoke" || mode == "--dxr-smoke")
        {
            const bool rayTrace = mode == "--opengl-compute-smoke"
                || mode == "--vulkan-compute-smoke" || mode == "--vulkan-rt-smoke" || mode == "--dxr-smoke";
            return RenderSmoke(backend, rayTrace, argc > 2 ? argv[2] : nullptr,
                argc > 3 ? argv[3] : nullptr);
        }
    }
    scene_editor::EditorApp app;
    std::string error;
    if (!app.Init(error))
    {
        std::cerr << error << '\n';
        app.Shutdown();
        return 1;
    }
    const int result = app.Run();
    app.Shutdown();
    return result;
}
