#include "Image.h"
#include "RhiDevice.h"
#include "RhiTexture.h"
#include "TextureLoader.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace
{
    void Require(bool condition)
    {
        if (!condition)
        {
            throw std::runtime_error("Image texture check failed.");
        }
    }

    template<typename Action>
    void RequireFailure(Action action)
    {
        bool failed = false;
        try
        {
            action();
        }
        catch (const std::exception&)
        {
            failed = true;
        }
        Require(failed);
    }
}

int main()
{
    try
    {
        const std::filesystem::path fixtures = "Source/Runtime/Image/Tests/Fixtures";
        const std::array<uint8_t, 24> expected
        {
            200, 40, 80, 128, 10, 20, 30, 255, 50, 60, 70, 255,
            80, 90, 100, 255, 110, 120, 130, 255, 140, 150, 160, 255,
        };
        libe::RhiDevice device;
        device.Initialize();
        for (const auto* name : { "sample.png", "sample-adam7.png", "sample.jpg", "sample.tga" })
        {
            const auto path = fixtures / name;
            const auto image = libe::Image::Load(path);
            Require(image.GetWidth() == 3 && image.GetHeight() == 2 && image.GetPixels().size() == 24);
            const auto pixels = image.GetPixels();
            if (std::string_view(name) == "sample.jpg")
            {
                for (size_t index = 0; index < pixels.size(); index += 4)
                {
                    Require(std::abs(static_cast<int>(pixels[index]) - 200) <= 3);
                    Require(std::abs(static_cast<int>(pixels[index + 1]) - 40) <= 3);
                    Require(std::abs(static_cast<int>(pixels[index + 2]) - 80) <= 3);
                    Require(pixels[index + 3] == std::byte{ 255 });
                }
            }
            else
            {
                for (size_t index = 0; index < pixels.size(); ++index)
                {
                    Require(static_cast<uint8_t>(pixels[index]) == expected[index]);
                }
            }
            auto texture = libe::LoadTexture(device, path);
            Require(texture->IsInitialized());
            RequireFailure([&]
            {
                texture->Initialize(device, { .Width = 3, .Height = 2, .Pixels = pixels });
            });
        }

        RequireFailure([&]
        {
            libe::Image::Load(fixtures / "missing.png");
        });
        const std::array<std::byte, 4> invalid{};
        RequireFailure([&]
        {
            libe::Image::Decode(invalid);
        });
        libe::RhiTexture texture;
        RequireFailure([&]
        {
            texture.Initialize(device, { .Width = 2, .Height = 2, .Pixels = invalid });
        });
        Require(!texture.IsInitialized());
        RequireFailure([&]
        {
            texture.Update(libe::RhiTextureRegion
            {
                .Width = 1,
                .Height = 1,
                .Pixels = invalid,
            });
        });
        texture.Initialize(device, { .Width = 1, .Height = 1, .Pixels = invalid });
        texture.Update(libe::RhiTextureRegion
        {
            .Width = 1,
            .Height = 1,
            .Pixels = invalid,
        });
        RequireFailure([&]
        {
            texture.Update(libe::RhiTextureRegion
            {
                .X = 1,
                .Width = 1,
                .Height = 1,
                .Pixels = invalid,
            });
        });
        RequireFailure([&]
        {
            texture.Update(libe::RhiTextureRegion
            {
                .Width = UINT32_MAX,
                .Height = UINT32_MAX,
                .Pixels = invalid,
            });
        });
        RequireFailure([&]
        {
            texture.Update(libe::RhiTextureRegion
            {
                .Width = 1,
                .Height = 1,
                .Pixels = std::span<const std::byte>(),
            });
        });
        libe::RhiTexture srgb;
        srgb.Initialize(device, libe::RhiTextureDesc
        {
            .Width = 3,
            .Height = 2,
            .Pixels = std::as_bytes(std::span(expected)),
            .Format = libe::RhiTextureFormat::Rgba8Srgb,
        });
        srgb.Update(libe::RhiTextureRegion
        {
            .X = 0,
            .Y = 0,
            .Width = 3,
            .Height = 2,
            .Pixels = std::as_bytes(std::span(expected)),
        });
        Require(srgb.IsInitialized());

        // Numeric outline data must preserve signed/out-of-range float values, with a 16-byte texel.
        const std::array<float, 8> curveData
        {
            -0.5f, 0.25f, 1.5f, 32.0f, 65536.0f, 0, -1, 2,
        };
        libe::RhiTexture dataTexture;
        dataTexture.Initialize(device, libe::RhiTextureDesc
        {
            .Width = 2,
            .Height = 1,
            .Pixels = std::as_bytes(std::span(curveData)),
            .Format = libe::RhiTextureFormat::Rgba32Float,
        });
        dataTexture.Update(libe::RhiTextureRegion
        {
            .X = 1,
            .Width = 1,
            .Height = 1,
            .Pixels = std::as_bytes(std::span(curveData).first(4)),
        });
        RequireFailure([&]
        {
            dataTexture.Update(libe::RhiTextureRegion
            {
                .Width = 1,
                .Height = 1,
                .Pixels = invalid,
            });
        });
        RequireFailure([&]
        {
            libe::RhiTexture badFormat;
            badFormat.Initialize(device, libe::RhiTextureDesc
            {
                .Width = 1,
                .Height = 1,
                .Pixels = invalid,
                .Format = static_cast<libe::RhiTextureFormat>(-1),
            });
        });
        device.Shutdown();
        texture.Update(libe::RhiTextureRegion
        {
            .Width = 1,
            .Height = 1,
            .Pixels = invalid,
        });
        Require(texture.IsInitialized());
        std::cout << "Image texture checks passed.\n";
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
