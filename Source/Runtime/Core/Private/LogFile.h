#pragma once

#include <cstdio>
#include <filesystem>
#include <memory>
#include <string_view>

namespace libe::detail
{
    class LogFile final
    {
    public:
        bool Open(const std::filesystem::path& executable);
        bool IsOpen() const noexcept;
        void Append(std::string_view line) noexcept;

    private:
        std::unique_ptr<std::FILE, decltype(&std::fclose)> m_file{nullptr, std::fclose};
    };
}
