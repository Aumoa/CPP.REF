#pragma once

#include "Widget.h"
#include <concepts>
#include <cstddef>
#include <memory>
#include <utility>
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
        ~Panel() noexcept override;

        // On failure, child retains ownership. Reject null, parented and cyclic children.
        Widget& AddChild(std::unique_ptr<Widget>&& child);
        template<std::derived_from<Widget> T>
            requires (!std::same_as<T, Widget>)
        Widget& AddChild(std::unique_ptr<T>&& child)
        {
            ValidateChild(child.get());
            auto* result = child.get();
            m_children.emplace_back(std::move(child));
            result->m_parent = this;
            return *result;
        }

        std::unique_ptr<Widget> RemoveChild(Widget& child) noexcept;
        void ClearChildren() noexcept;
        std::size_t GetChildCount() const noexcept;
        Widget* GetChild(std::size_t index) noexcept;
        const Widget* GetChild(std::size_t index) const noexcept;

    private:
        void ValidateChild(const Widget* child) const;
        std::vector<std::unique_ptr<Widget>> m_children;
    };
}
