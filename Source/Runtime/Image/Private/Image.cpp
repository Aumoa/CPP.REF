#include "Image.h"
#include <stb_image.h>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>

namespace libe
{
    namespace
    {
        constexpr auto kMaxEncodedBytes = 64 * 1024 * 1024;
    }

    Image Image::Decode(std::span<const std::byte> encoded)
    {
        if (encoded.empty() || encoded.size() > kMaxEncodedBytes)
        {
            throw std::invalid_argument("Encoded image must be nonempty and at most 64 MiB.");
        }

        int width = 0;
        int height = 0;
        int components = 0;
        using Pixels = std::unique_ptr<stbi_uc, decltype(&stbi_image_free)>;
        Pixels pixels(stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(encoded.data()),
            static_cast<int>(encoded.size()), &width, &height, &components, STBI_rgb_alpha), stbi_image_free);
        if (!pixels)
        {
            const char* reason = stbi_failure_reason();
            throw std::runtime_error(std::string("Image decoding failed: ") + (reason ? reason : "unknown error"));
        }

        const size_t size = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
        const auto* first = reinterpret_cast<const std::byte*>(pixels.get());
        Image result;
        result.m_width = static_cast<uint32_t>(width);
        result.m_height = static_cast<uint32_t>(height);
        result.m_pixels.assign(first, first + size);
        return result;
    }

    Image Image::Load(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file)
        {
            throw std::runtime_error("Cannot open image file.");
        }

        const auto size = file.tellg();
        if (size <= 0 || size > kMaxEncodedBytes)
        {
            throw std::invalid_argument("Encoded image must be nonempty and at most 64 MiB.");
        }

        std::vector<std::byte> data(static_cast<size_t>(size));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(data.data()), size))
        {
            throw std::runtime_error("Cannot read image file.");
        }
        return Decode(data);
    }

    uint32_t Image::GetWidth() const noexcept
    {
        return m_width;
    }

    uint32_t Image::GetHeight() const noexcept
    {
        return m_height;
    }

    std::span<const std::byte> Image::GetPixels() const noexcept
    {
        return m_pixels;
    }
}
