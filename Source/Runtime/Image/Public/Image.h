#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace libe
{
    // Decoded, tightly packed, top-to-bottom RGBA8 pixels with straight alpha.
    class Image final
    {
    public:
        static Image Decode(std::span<const std::byte> encoded);
        static Image Load(const std::filesystem::path& path);

        uint32_t GetWidth() const noexcept;
        uint32_t GetHeight() const noexcept;
        std::span<const std::byte> GetPixels() const noexcept;

    private:
        Image() = default;

        uint32_t m_width = 0;
        uint32_t m_height = 0;
        std::vector<std::byte> m_pixels;
    };
}
