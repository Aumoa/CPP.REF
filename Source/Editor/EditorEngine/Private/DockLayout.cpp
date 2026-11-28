#include "DockLayout.h"
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iterator>
#include <locale>
#include <stdexcept>
#include <string>

namespace libe
{
    namespace
    {
        constexpr std::uintmax_t kMaxFileSize = 1024 * 1024;
        constexpr unsigned kMaxDepth = 64;
        constexpr unsigned kMaxFloatingWindows = 32;
        constexpr unsigned kMaxTabsPerGroup = 256;
        constexpr std::size_t kMaxIdUnits = 256;
        constexpr std::string_view kVersion = "libe-dock-layout-2";
        constexpr std::string_view kLegacyVersion = "libe-dock-layout-1";

        [[noreturn]] void InvalidLayout()
        {
            throw std::runtime_error("Invalid or unsupported editor layout.");
        }

        // Encode the exact UTF-16 units, including ID whitespace and unpaired surrogates.
        String ReadTabId(std::istream& input)
        {
            std::string hex;
            if (!(input >> hex) || hex.empty() || hex.size() % 4 != 0 || hex.size() / 4 > kMaxIdUnits)
            {
                InvalidLayout();
            }
            std::u16string units;
            units.reserve(hex.size() / 4);
            for (std::size_t index = 0; index < hex.size(); index += 4)
            {
                uint16_t unit = 0;
                const auto* start = hex.data() + index;
                const auto parsed = std::from_chars(start, start + 4, unit, 16);
                if (parsed.ec != std::errc() || parsed.ptr != start + 4)
                {
                    InvalidLayout();
                }
                units.push_back(static_cast<char16_t>(unit));
            }
            return String(units);
        }

        DockLayoutNode ReadNode(std::istream& input, unsigned depth)
        {
            char kind = 0;
            if (depth >= kMaxDepth || !(input >> kind))
            {
                InvalidLayout();
            }

            DockLayoutNode node;
            if (kind == 'S')
            {
                unsigned horizontal = 0;
                auto& minimum = node.MinimumSizes;
                if (!(input >> horizontal >> node.Ratio >> minimum[0] >> minimum[1]) || horizontal > 1 ||
                    !std::isfinite(node.Ratio) || node.Ratio < 0 || node.Ratio > 1 ||
                    !std::isfinite(minimum[0]) || minimum[0] < 0 ||
                    !std::isfinite(minimum[1]) || minimum[1] < 0)
                {
                    InvalidLayout();
                }
                node.IsHorizontal = horizontal != 0;
                for (auto& child : node.Children)
                {
                    child = std::make_unique<DockLayoutNode>(ReadNode(input, depth + 1));
                }
            }
            else if (kind == 'T')
            {
                unsigned count = 0;
                if (!(input >> count >> node.ActiveTab) || count > kMaxTabsPerGroup ||
                    (count != 0 ? node.ActiveTab >= count : node.ActiveTab != 0))
                {
                    InvalidLayout();
                }

                node.Tabs.reserve(count);
                for (unsigned index = 0; index < count; ++index)
                {
                    node.Tabs.push_back(ReadTabId(input));
                }
            }
            else
            {
                InvalidLayout();
            }
            return node;
        }

        void WriteNode(std::string& output, const DockLayoutNode& node, unsigned depth)
        {
            if (depth >= kMaxDepth)
            {
                InvalidLayout();
            }
            if (node.Children[0])
            {
                fmt::format_to(std::back_inserter(output), "S {} {} {} {}\n", static_cast<int>(node.IsHorizontal),
                    node.Ratio, node.MinimumSizes[0], node.MinimumSizes[1]);
                for (const auto& child : node.Children)
                {
                    WriteNode(output, *child, depth + 1);
                }
                return;
            }

            if (node.Tabs.size() > kMaxTabsPerGroup)
            {
                InvalidLayout();
            }
            fmt::format_to(std::back_inserter(output), "T {} {}\n", node.Tabs.size(), node.ActiveTab);
            for (const auto& tab : node.Tabs)
            {
                if (tab.View().empty() || tab.View().size() > kMaxIdUnits)
                {
                    InvalidLayout();
                }
                for (const auto unit : tab.View())
                {
                    fmt::format_to(std::back_inserter(output), "{:04x}", static_cast<uint16_t>(unit));
                }
                output.push_back('\n');
            }
        }
    }

    std::optional<DockLayout> ReadDockLayout(const std::filesystem::path& path)
    {
        if (!std::filesystem::exists(path))
        {
            return std::nullopt;
        }
        if (std::filesystem::file_size(path) > kMaxFileSize)
        {
            InvalidLayout();
        }
        std::ifstream input(path, std::ios::binary);
        input.imbue(std::locale::classic());
        std::string version;
        unsigned count = 0;
        if (!(input >> version >> count) || (version != kVersion && version != kLegacyVersion) ||
            count > kMaxFloatingWindows)
        {
            InvalidLayout();
        }

        DockLayout layout
        {
            .Main = ReadNode(input, 0),
            .Floating = {},
            .IsLegacy = version == kLegacyVersion,
        };
        layout.Floating.reserve(count);
        for (unsigned index = 0; index < count; ++index)
        {
            WindowGeometry bounds;
            if (!(input >> bounds.Position.X >> bounds.Position.Y >> bounds.Width >> bounds.Height) ||
                !std::isfinite(bounds.Position.X) || !std::isfinite(bounds.Position.Y) ||
                std::abs(bounds.Position.X) > 100000 || std::abs(bounds.Position.Y) > 100000 ||
                bounds.Width == 0 || bounds.Height == 0 || bounds.Width > 16384 || bounds.Height > 16384)
            {
                InvalidLayout();
            }
            layout.Floating.push_back(FloatingDockLayout
            {
                .Geometry = bounds,
                .Root = ReadNode(input, 0),
            });
        }

        char trailing = 0;
        if (input >> trailing)
        {
            InvalidLayout();
        }
        return layout;
    }

    void WriteDockLayout(const std::filesystem::path& path, const DockLayout& layout)
    {
        if (layout.Floating.size() > kMaxFloatingWindows)
        {
            InvalidLayout();
        }
        auto output = fmt::format("{} {}\n", kVersion, layout.Floating.size());
        WriteNode(output, layout.Main, 0);
        for (const auto& window : layout.Floating)
        {
            const auto& bounds = window.Geometry;
            fmt::format_to(std::back_inserter(output), "{} {} {} {}\n",
                bounds.Position.X, bounds.Position.Y, bounds.Width, bounds.Height);
            WriteNode(output, window.Root, 0);
        }
        if (output.size() > kMaxFileSize)
        {
            InvalidLayout();
        }

        std::filesystem::create_directories(path.parent_path());
        auto temporary = path;
        temporary += fmt::format(".{}.tmp", std::chrono::steady_clock::now().time_since_epoch().count());
        try
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            file.exceptions(std::ios::failbit | std::ios::badbit);
            file.write(output.data(), static_cast<std::streamsize>(output.size()));
            file.close();
            std::filesystem::rename(temporary, path);
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            throw;
        }
    }
}
