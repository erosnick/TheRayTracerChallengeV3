#include "EditorApp.h"

#include <iostream>

int main()
{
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
