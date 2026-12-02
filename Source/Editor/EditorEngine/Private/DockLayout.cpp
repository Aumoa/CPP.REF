#include "DockLayout.h"
#include <algorithm>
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
    void PruneDockLayout(DockLayout& layout, const std::function<bool(const String&)>& isAvailable)
    {
        const auto prune = [&](this const auto& visit, DockLayoutNode& node) -> bool
        {
            if (node.Children[0])
            {
                const bool first = visit(*node.Children[0]);
                const bool second = visit(*node.Children[1]);
                if (first != second)
                {
                    auto remaining = std::move(node.Children[first ? 0 : 1]);
                    node = std::move(*remaining);
                }
                else if (!first)
                {
                    node = DockLayoutNode();
                }
                return first || second;
            }

            const auto active = node.Tabs.empty() ? String() : node.Tabs[node.ActiveTab];
            std::erase_if(node.Tabs, [&](const String& id)
            {
                return !isAvailable(id);
            });
            const auto selected = std::ranges::find(node.Tabs, active);
            node.ActiveTab = selected == node.Tabs.end() ? 0 : static_cast<std::size_t>(selected - node.Tabs.begin());
            return !node.Tabs.empty();
        };
        prune(layout.Main);
        for (auto& window : layout.Floating)
        {
            prune(window.Root);
        }
        std::erase_if(layout.Floating, [](const FloatingDockLayout& window)
        {
            return !window.Root.Children[0] && window.Root.Tabs.empty();
        });
    }

    namespace
    {
        constexpr std::uintmax_t kMaxFileSize = 1024 * 1024;
        constexpr unsigned kMaxDepth = 64;
        constexpr unsigned kMaxFloatingWindows = 32;
        constexpr unsigned kMaxTabsPerGroup = 256;
        constexpr std::size_t kMaxIdUnits = 256;
        constexpr std::string_view kVersion = "libe-dock-layout-3";
        constexpr std::string_view kClientBoundsVersion = "libe-dock-layout-2";
        constexpr std::string_view kLegacyVersion = "libe-dock-layout-1";

        [[noreturn]] void InvalidLayout()
        {
            throw std::runtime_error("Invalid or unsupported editor layout.");
        }

        WindowPoint ReadPosition(std::istream& input)
        {
            WindowPoint position;
            if (!(input >> position.X >> position.Y) || !std::isfinite(position.X) || !std::isfinite(position.Y) ||
                std::abs(position.X) > 100000 || std::abs(position.Y) > 100000)
            {
                InvalidLayout();
            }
            return position;
        }

        WindowPlacement ReadPlacement(std::istream& input, bool hasMaximized)
        {
            WindowPlacement placement;
            auto& bounds = placement.Normal;
            bounds.Position = ReadPosition(input);
            int maximized = 0;
            int displayPresent = 0;
            if (!(input >> bounds.Width >> bounds.Height) ||
                bounds.Width == 0 || bounds.Height == 0 || bounds.Width > 16384 || bounds.Height > 16384 ||
                (hasMaximized && (!(input >> maximized >> displayPresent) || (maximized != 0 && maximized != 1) ||
                    (displayPresent != 0 && displayPresent != 1))))
            {
                InvalidLayout();
            }
            placement.IsMaximized = maximized != 0;
            if (displayPresent != 0)
            {
                placement.Display = ReadPosition(input);
            }
            return placement;
        }

        void WritePlacement(std::string& output, const WindowPlacement& placement)
        {
            const auto& bounds = placement.Normal;
            fmt::format_to(std::back_inserter(output), "{} {} {} {} {} {}",
                bounds.Position.X, bounds.Position.Y, bounds.Width, bounds.Height, placement.IsMaximized ? 1 : 0,
                placement.Display ? 1 : 0);
            if (placement.Display)
            {
                fmt::format_to(std::back_inserter(output), " {} {}", placement.Display->X, placement.Display->Y);
            }
            output.push_back('\n');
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
        if (!(input >> version >> count) ||
            (version != kVersion && version != kClientBoundsVersion && version != kLegacyVersion) ||
            count > kMaxFloatingWindows)
        {
            InvalidLayout();
        }

        const bool hasFramePlacements = version == kVersion;
        std::optional<WindowPlacement> mainPlacement;
        if (hasFramePlacements)
        {
            int present = 0;
            if (!(input >> present) || (present != 0 && present != 1))
            {
                InvalidLayout();
            }
            if (present != 0)
            {
                mainPlacement = ReadPlacement(input, true);
            }
        }

        DockLayout layout
        {
            .Main = ReadNode(input, 0),
            .Floating = {},
            .MainPlacement = mainPlacement,
            .HasFramePlacements = hasFramePlacements,
            .IsLegacy = version == kLegacyVersion,
        };
        layout.Floating.reserve(count);
        for (unsigned index = 0; index < count; ++index)
        {
            layout.Floating.push_back(FloatingDockLayout
            {
                .Placement = ReadPlacement(input, hasFramePlacements),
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
        auto output = fmt::format("{} {}\n{}\n", kVersion, layout.Floating.size(), layout.MainPlacement ? 1 : 0);
        if (layout.MainPlacement)
        {
            WritePlacement(output, *layout.MainPlacement);
        }
        WriteNode(output, layout.Main, 0);
        for (const auto& window : layout.Floating)
        {
            WritePlacement(output, window.Placement);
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
