#pragma once

#include <cstdio>
#include <functional>
#include <string>

namespace scene_editor
{
    // 渲染和着色器重载在 UI 线程执行。Runtime 保留 stderr 输出。
    inline thread_local std::function<void(const std::string&)> renderErrorSink;

    inline void ReportRenderError(const std::string& message)
    {
        if (renderErrorSink)
        {
            renderErrorSink(message);
            return;
        }

        std::fprintf(stderr, "%s\n", message.c_str());
    }
}
