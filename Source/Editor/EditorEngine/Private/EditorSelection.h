#pragma once

#include "Actor.h"
#include "WeakPtr.h"
#include "AssetMetadata.h"
#include <optional>

namespace libe
{
    class EditorSelection final
    {
    public:
        SharedPtr<Actor> GetActor() const noexcept
        {
            return m_actor.Lock();
        }

        void SetActor(const SharedPtr<Actor>& actor) noexcept
        {
            m_asset.reset();
            m_actor = actor;
        }

        const std::optional<AssetMetadata>& GetAsset() const noexcept
        {
            return m_asset;
        }

        void SetAsset(AssetMetadata asset)
        {
            m_actor = {};
            m_asset = std::move(asset);
        }

    private:
        WeakPtr<Actor> m_actor;
        std::optional<AssetMetadata> m_asset;
    };
}
