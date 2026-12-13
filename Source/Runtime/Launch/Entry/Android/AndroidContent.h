#pragma once

#include <android/asset_manager.h>
#include <android/native_activity.h>
#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace libe
{
    // AssetRegistry and the individual asset readers share a filesystem root on all platforms.
    inline std::filesystem::path PrepareAndroidContent(const ANativeActivity& activity)
    {
        const auto open = [&](const char* name, int mode)
        {
            std::unique_ptr<AAsset, decltype(&AAsset_close)> asset(
                AAssetManager_open(activity.assetManager, name, mode), AAsset_close);
            if (!asset)
            {
                throw std::runtime_error(std::string("Missing APK asset: ") + name);
            }
            return asset;
        };
        const auto index = open("Content.txt", AASSET_MODE_BUFFER);
        const auto* data = static_cast<const char*>(AAsset_getBuffer(index.get()));
        if (!data || !activity.internalDataPath || !*activity.internalDataPath)
        {
            throw std::runtime_error("Android player content is unavailable.");
        }

        // An APK update can remove or rename assets. Never index files from the previous install.
        const auto root = std::filesystem::path(activity.internalDataPath) / "libe-player";
        std::filesystem::remove_all(root);
        std::string_view paths(data, AAsset_getLength64(index.get()));
        std::array<char, 32768> buffer;
        while (!paths.empty())
        {
            const auto end = paths.find('\n');
            const std::filesystem::path relative(paths.substr(0, end));
            if (relative.empty() || relative.is_absolute() || relative.lexically_normal() != relative ||
                *relative.begin() == "..")
            {
                throw std::runtime_error("Invalid APK content path.");
            }
            const auto source = open(relative.c_str(), AASSET_MODE_STREAMING);
            const auto destination = root / relative;
            std::filesystem::create_directories(destination.parent_path());
            std::ofstream output(destination, std::ios::binary);
            while (const auto count = AAsset_read(source.get(), buffer.data(), buffer.size()))
            {
                if (count < 0)
                {
                    throw std::runtime_error("Could not read APK asset: " + relative.string());
                }
                output.write(buffer.data(), count);
            }
            output.close();
            if (!output || std::filesystem::file_size(destination) != static_cast<uint64_t>(AAsset_getLength64(source.get())))
            {
                throw std::runtime_error("Could not stage APK asset: " + relative.string());
            }
            paths.remove_prefix(end == paths.npos ? paths.size() : end + 1);
        }
        return root;
    }
}
