#pragma once

#include "Object.h"
#include "Widget.generated.h"

namespace libe
{
    class Panel;

    // Managed identity with explicit single-owner widget tree lifetime.
    LIBECLASS()
    class Widget : public Object
    {
        LIBEGBODY()

    public:
        Widget() noexcept = default;
        ~Widget() noexcept override = default;
        Widget(const Widget&) = delete;
        Widget& operator=(const Widget&) = delete;
        Widget(Widget&&) = delete;
        Widget& operator=(Widget&&) = delete;

        Panel* GetParent() noexcept;
        const Panel* GetParent() const noexcept;

    private:
        friend class Panel;
        Panel* m_parent = nullptr;
    };
}
