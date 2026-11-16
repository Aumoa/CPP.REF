#pragma once

namespace libe
{
    class Panel;

    // Widgets form a single-owner tree and are not managed Objects.
    class Widget
    {
    public:
        Widget() noexcept = default;
        virtual ~Widget() noexcept = default;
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
