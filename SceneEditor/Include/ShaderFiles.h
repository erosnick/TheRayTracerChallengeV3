#pragma once

#include <filesystem>
#include <string>

namespace scene_editor::shader_files
{
    std::filesystem::path Path(const wchar_t* relative);
    bool Read(const wchar_t* relative, std::string& source,
              std::filesystem::file_time_type& stamp, std::string& error);
    bool Changed(const wchar_t* relative, std::filesystem::file_time_type& stamp);
    void Stamp(const wchar_t* relative, std::filesystem::file_time_type& stamp);
}
