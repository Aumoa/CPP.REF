#pragma once

#include "SharedRef.h"
#include "Widget.generated.h"

namespace libe
{
    class Panel;

    // Managed identity with shared ownership and one non-owning tree parent.
    LIBECLASS()
    class Widget : public Object
    {
        GENERATED_BODY()

    public:
        Widget() noexcept = default;
        virtual ~Widget() noexcept override = default;
        Widget(const Widget&) = delete;
        Widget& operator=(const Widget&) = delete;
        Widget(Widget&&) = delete;
        Widget& operator=(Widget&&) = delete;

        Panel* GetParent() noexcept;
        const Panel* GetParent() const noexcept;

    private:
        friend class Panel;
        virtual void OnDestroy() noexcept final;
        // Infrastructure hook. Panels seal subtree cleanup; user lifecycle hooks are separate.
        virtual void DestroyChildren() noexcept;
        Panel* m_parent = nullptr;
    };
}
