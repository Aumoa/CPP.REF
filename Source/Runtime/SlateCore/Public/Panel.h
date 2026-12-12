#pragma once

#include "NativeGameApi.h"
#include "Widget.h"
#include <any>
#include <cstddef>
#include <vector>
#include "Panel.generated.h"

namespace libe
{
    // Owns ordered children. Borrowed pointers are invalidated by child destruction.
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(push)
#pragma warning(disable: 4251 4275)
#endif
    LIBECLASS()
    class LIBE_GAME_API Panel : public Widget
    {
        GENERATED_BODY()

    public:
        Panel() noexcept = default;
        virtual ~Panel() noexcept override;

        // Retains a detached live child. Rejects invalid, parented and cyclic children.
        LIBEFUNCTION()
        SharedRef<Widget> AddChild(const SharedRef<Widget>& child);
        // Detaches without destroying, for reparenting. Use Object.Destroy for deletion.
        SharedPtr<Widget> RemoveChild(Widget& child) noexcept;
        // Replaces a live child in its existing slot and returns it detached.
        SharedPtr<Widget> ReplaceChild(Widget& child, const SharedRef<Widget>& replacement);
        LIBEFUNCTION()
        SharedPtr<Widget> DetachChild(const SharedRef<Widget>& child) noexcept;
        LIBEFUNCTION()
        void ClearChildren() noexcept;
        std::size_t GetChildCount() const noexcept;
        Widget* GetChild(std::size_t index) noexcept;
        const Widget* GetChild(std::size_t index) const noexcept;

    protected:
        explicit Panel(std::size_t childLimit) noexcept;
        SharedRef<Widget> AttachChild(const SharedRef<Widget>& child, std::any layout);

        template<class T>
        const T* GetChildLayout(std::size_t index) const noexcept
        {
            return std::any_cast<T>(&m_children[index].Layout);
        }

        template<class T>
        void SetChildLayout(Widget& child, const T& layout)
        {
            auto& stored = GetChildLayout(child);
            const auto* previous = std::any_cast<T>(&stored);
            if (previous == nullptr || *previous != layout)
            {
                stored = layout;
                InvalidateLayout();
            }
        }

        virtual void OnChildrenChanged() noexcept;

    private:
        void ValidateChild(const Widget* child, bool adding) const;
        std::any& GetChildLayout(Widget& child);
        virtual void DestroyChildren() noexcept final;

        struct Child
        {
            SharedPtr<Widget> Value;
            Widget* Pointer;
            std::any Layout;
        };

        std::vector<Child> m_children;
        std::size_t m_childLimit = static_cast<std::size_t>(-1);
        bool m_isClearing = false;
        bool m_isDestroying = false;
    };
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(pop)
#endif
}
