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
        LIBEGBODY()

    public:
        virtual ~Panel() noexcept override;

        // Retains a detached live child. Rejects null, parented and cyclic children.
        SharedPtr<Widget> AddChild(const SharedPtr<Widget>& child);
        // Detaches without destroying, for reparenting. Use Object.Destroy for deletion.
        SharedPtr<Widget> RemoveChild(Widget& child) noexcept;
        void ClearChildren() noexcept;
        std::size_t GetChildCount() const noexcept;
        Widget* GetChild(std::size_t index) noexcept;
        const Widget* GetChild(std::size_t index) const noexcept;
        SharedPtr<Widget> GetChildReference(std::size_t index) noexcept;
        SharedPtr<const Widget> GetChildReference(std::size_t index) const noexcept;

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
