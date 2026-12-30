#include "ShaderFiles.h"

#include <fstream>
#include <iterator>

#include <Windows.h>

namespace scene_editor::shader_files
{
    std::filesystem::path Path(const wchar_t* relative)
    {
        std::wstring executable(32768, L'\0');
        const DWORD length = GetModuleFileNameW(nullptr, executable.data(),
            static_cast<DWORD>(executable.size()));
        if (length == 0 || length >= executable.size())
        {
            return {};
        }

        executable.resize(length);
        return std::filesystem::path(executable).parent_path() / L"Shaders" / relative;
    }

    bool Read(const wchar_t* relative, std::string& source,
              std::filesystem::file_time_type& stamp, std::string& error)
    {
        const auto path = Path(relative);
        std::ifstream input(path, std::ios::binary);
        if (!input)
        {
            error = "Cannot open shader: " + path.string();
            return false;
        }

        source.assign(std::istreambuf_iterator<char>(input), {});
        if (input.bad())
        {
            error = "Cannot read shader: " + path.string();
            return false;
        }

        stamp = std::filesystem::last_write_time(path);
        return true;
    }

    bool Changed(const wchar_t* relative, std::filesystem::file_time_type& stamp)
    {
        std::error_code error;
        const auto current = std::filesystem::last_write_time(Path(relative), error);
        if (error || current == stamp)
        {
            return false;
        }

        stamp = current;
        return true;
    }

    void Stamp(const wchar_t* relative, std::filesystem::file_time_type& stamp)
    {
        std::error_code error;
        const auto current = std::filesystem::last_write_time(Path(relative), error);
        if (!error)
        {
            stamp = current;
        }
    }
}
