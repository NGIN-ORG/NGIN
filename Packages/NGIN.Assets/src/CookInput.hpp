#pragma once

#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/Serialization/Core/ParseLimits.hpp>
#include <stdexcept>
#include <string>

namespace NGIN::Assets
{
    inline auto ReadCookInput(IO::IFileSystem& fs, const IO::Path& path) -> Text::String
    {
        const auto info = fs.GetInfo(path);
        if (!info || !info->exists) throw std::runtime_error("Cannot access " + std::string(path.View()));
        if (info->size > Serialization::ParseLimits{}.maxInputBytes)
            throw std::runtime_error("Source exceeds parser limit: " + std::string(path.View()));
        auto text = IO::ReadAllText(fs, path);
        if (!text) throw std::runtime_error(std::string(path.View()) + ": " + text.error().message.CStr());
        return std::move(*text);
    }
}
