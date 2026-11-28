#include "AssetMetadata.h"

#include <fstream>
#include <stdexcept>

namespace libe
{
    namespace
    {
        constexpr auto kMaxMetadataBytes = 64 * 1024;
        constexpr std::string_view kSettingsPrefix = "settings.";

        std::runtime_error MetadataError(const std::filesystem::path& path, std::string_view reason)
        {
            const auto utf8Path = path.u8string();
            return std::runtime_error("Asset metadata '" + std::string(utf8Path.begin(), utf8Path.end()) +
                "': " + std::string(reason));
        }

        std::string_view Trim(std::string_view value) noexcept
        {
            constexpr std::string_view whitespace = " \t\r";
            const auto first = value.find_first_not_of(whitespace);
            if (first == std::string_view::npos)
            {
                return {};
            }
            return value.substr(first, value.find_last_not_of(whitespace) - first + 1);
        }

        bool IsGuid(std::string_view guid) noexcept
        {
            if (guid.size() != 36 || guid == "00000000-0000-0000-0000-000000000000")
            {
                return false;
            }

            for (std::size_t index = 0; index < guid.size(); ++index)
            {
                const auto character = guid[index];
                if (index == 8 || index == 13 || index == 18 || index == 23)
                {
                    if (character != '-')
                    {
                        return false;
                    }
                }
                else if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')))
                {
                    return false;
                }
            }
            return true;
        }
    }

    std::filesystem::path GetAssetMetadataPath(const std::filesystem::path& assetPath)
    {
        auto path = assetPath;
        path += ".meta";
        return path;
    }

    AssetMetadata LoadAssetMetadata(const std::filesystem::path& assetPath)
    {
        const auto path = GetAssetMetadataPath(assetPath);
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file)
        {
            throw MetadataError(path, "could not open the metadata file.");
        }
        const auto size = static_cast<std::streamoff>(file.tellg());
        if (size < 1 || size > kMaxMetadataBytes)
        {
            throw MetadataError(path, "file size is outside the supported range.");
        }

        std::string contents(static_cast<std::size_t>(size), '\0');
        file.seekg(0);
        if (!file.read(contents.data(), size) || contents.contains('\0'))
        {
            throw MetadataError(path, "could not read a text metadata file.");
        }

        AssetMetadata metadata;
        std::string_view version;
        std::string_view remaining = contents;
        if (remaining.starts_with("\xef\xbb\xbf"))
        {
            remaining.remove_prefix(3);
        }
        while (!remaining.empty())
        {
            const auto end = remaining.find('\n');
            const auto line = Trim(remaining.substr(0, end));
            remaining.remove_prefix(end == std::string_view::npos ? remaining.size() : end + 1);
            if (line.empty() || line.starts_with('#'))
            {
                continue;
            }

            const auto separator = line.find('=');
            if (separator == std::string_view::npos)
            {
                throw MetadataError(path, "expected key = value.");
            }
            const auto key = Trim(line.substr(0, separator));
            const auto value = Trim(line.substr(separator + 1));
            if (key == "version" && version.empty() && !value.empty())
            {
                version = value;
            }
            else if (key == "guid" && metadata.Guid.empty() && IsGuid(value))
            {
                metadata.Guid = value;
            }
            else if (key == "type" && metadata.Type.empty() && !value.empty())
            {
                metadata.Type = value;
            }
            else if (!key.starts_with(kSettingsPrefix) || key.size() == kSettingsPrefix.size() ||
                !metadata.Settings.try_emplace(std::string(key.substr(kSettingsPrefix.size())), value).second)
            {
                throw MetadataError(path, "invalid or duplicate field '" + std::string(key) + "'.");
            }
        }

        if (version != "1" || metadata.Guid.empty() || metadata.Type.empty())
        {
            throw MetadataError(path, "expected version 1, a GUID and an asset type.");
        }
        return metadata;
    }
}
