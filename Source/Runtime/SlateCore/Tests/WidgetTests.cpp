#include "Panel.h"
#include <iostream>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace
{
    void Require(bool value)
    {
        if (!value)
        {
            throw std::runtime_error("Widget tree check failed.");
        }
    }

    class TrackedWidget final : public libe::Widget
    {
    public:
        explicit TrackedWidget(bool& destroyedDetached) : m_destroyedDetached(destroyedDetached)
        {
        }

        ~TrackedWidget() noexcept override
        {
            m_destroyedDetached = GetParent() == nullptr;
        }

    private:
        bool& m_destroyedDetached;
    };
}

int main()
{
    static_assert(!std::is_copy_constructible_v<libe::Widget>);
    static_assert(!std::is_move_constructible_v<libe::Panel>);
    static_assert(std::is_same_v<decltype(std::declval<const libe::Panel&>().GetChild(0)), const libe::Widget*>);

    bool destroyedDetached = false;
    libe::Panel root;
    std::unique_ptr<libe::Widget> child = std::make_unique<TrackedWidget>(destroyedDetached);
    auto* borrowed = child.get();
    Require(&root.AddChild(std::move(child)) == borrowed);
    Require(!child && root.GetChildCount() == 1 && root.GetChild(0) == borrowed);
    Require(borrowed->GetParent() == &root && root.GetChild(1) == nullptr);

    libe::Panel other;
    Require(!other.RemoveChild(*borrowed));
    auto detached = root.RemoveChild(*borrowed);
    Require(detached.get() == borrowed && borrowed->GetParent() == nullptr && root.GetChildCount() == 0);
    other.AddChild(std::move(detached));
    other.ClearChildren();
    Require(destroyedDetached && other.GetChildCount() == 0);

    std::unique_ptr<libe::Widget> empty;
    try
    {
        root.AddChild(std::move(empty));
        throw std::runtime_error("Null child accepted.");
    }
    catch (const std::invalid_argument&)
    {
    }

    auto ancestor = std::make_unique<libe::Panel>();
    auto nested = std::make_unique<libe::Panel>();
    auto* nestedPointer = nested.get();
    ancestor->AddChild(std::move(nested));
    try
    {
        nestedPointer->AddChild(std::move(ancestor));
        throw std::runtime_error("Widget cycle accepted.");
    }
    catch (const std::invalid_argument&)
    {
        Require(ancestor != nullptr && nestedPointer->GetParent() == ancestor.get());
    }

    std::cout << "Widget tree checks passed.\n";
}
