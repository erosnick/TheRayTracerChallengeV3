#pragma once

#include <filesystem>
#include <string>

#ifndef GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_NONE
#endif
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <ImGuizmo.h>

#include "Renderer.h"
#include "SceneTypes.h"

namespace scene_editor
{
    class EditorApp
    {
    public:
        bool Init(std::string& error);
        int Run();
        void Shutdown();

    private:
        void DrawUi();
        void SetupDock(ImGuiID dockId, const ImVec2& size);
        void DrawToolbar();
        void DrawScenePanel();
        void DrawViewport();
        void DrawInspector();
        void DrawGizmo(const ImVec2& origin, const ImVec2& size);
        void HandleViewportInput(bool hovered, const ImVec2& origin, const ImVec2& size);
        void AddObject(ObjectType type);
        void SceneFile(bool save);

        GLFWwindow* window_ = nullptr;
        Scene scene_;
        Camera camera_;
        Renderer renderer_;
        ImGuizmo::OPERATION gizmoOperation_ = ImGuizmo::TRANSLATE;
        ImGuizmo::MODE gizmoMode_ = ImGuizmo::LOCAL;
        std::filesystem::path scenePath_ = "scene.yaml";
        std::string status_;
        bool dockReady_ = false;
        bool flying_ = false;
    };
}
