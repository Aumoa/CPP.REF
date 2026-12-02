#pragma once

#include "String_.h"
#include "WindowDesc.h"
#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace libe
{
    struct DockLayoutNode
    {
        std::array<std::unique_ptr<DockLayoutNode>, 2> Children;
        bool IsHorizontal = true;
        float Ratio = 0.5f;
        std::array<float, 2> MinimumSizes{};
        std::vector<String> Tabs;
        std::size_t ActiveTab = 0;
    };

    struct FloatingDockLayout
    {
        WindowPlacement Placement;
        DockLayoutNode Root;
    };

    struct DockLayout
    {
        DockLayoutNode Main;
        std::vector<FloatingDockLayout> Floating;
        std::optional<WindowPlacement> MainPlacement = std::nullopt;
        bool HasFramePlacements = true;
        bool IsLegacy = false;
    };

    std::optional<DockLayout> ReadDockLayout(const std::filesystem::path& path);
    void WriteDockLayout(const std::filesystem::path& path, const DockLayout& layout);
    void PruneDockLayout(DockLayout& layout, const std::function<bool(const String&)>& isAvailable);
}
