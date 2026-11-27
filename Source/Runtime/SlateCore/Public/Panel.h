#pragma once

#include "Widget.h"
#include <cstddef>
#include <vector>
#include "Panel.generated.h"

namespace libe
{
    // Owns ordered children. Borrowed pointers are invalidated by child destruction.
    LIBECLASS()
    class Panel : public Widget
    {
        GENERATED_BODY()

    public:
        virtual ~Panel() noexcept override;

        // Retains a detached live child. Rejects invalid, parented and cyclic children.
        SharedRef<Widget> AddChild(const SharedRef<Widget>& child);
        // Detaches without destroying, for reparenting. Use Object.Destroy for deletion.
        SharedPtr<Widget> RemoveChild(Widget& child) noexcept;
        void ClearChildren() noexcept;
        std::size_t GetChildCount() const noexcept;
        Widget* GetChild(std::size_t index) noexcept;
        const Widget* GetChild(std::size_t index) const noexcept;

    private:
        void ValidateChild(const Widget* child) const;
        virtual void DestroyChildren() noexcept final;

        struct Child
        {
            SharedPtr<Widget> Value;
            Widget* Pointer;
        };

        std::vector<Child> m_children;
        bool m_isClearing = false;
        bool m_isDestroying = false;
    };
}
