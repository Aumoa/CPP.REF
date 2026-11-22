#include "ColorBlock.h"
#include "GlyphWidget.h"
#include <cmath>
#include "Panel.h"
#include <iostream>
#include "WeakPtr.h"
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

        virtual ~TrackedWidget() noexcept override
        {
            m_destroyedDetached = GetParent() == nullptr;
        }

    private:
        bool& m_destroyedDetached;
    };
    class CleanupWidget final : public libe::Widget
    {
    public:
        CleanupWidget(libe::SharedPtr<libe::Panel>& owner, const libe::SharedPtr<libe::Widget>& candidate, bool& rejected) noexcept
            : m_owner(owner)
            , m_candidate(candidate)
            , m_rejected(rejected)
        {
        }

        virtual ~CleanupWidget() noexcept override
        {
            try
            {
                m_owner->AddChild(m_candidate);
            }
            catch (const std::logic_error&)
            {
                m_rejected = GetParent() == nullptr && m_owner->GetChildCount() == 0;
            }

            m_owner->ClearChildren();
            m_owner.Reset();
        }

    private:
        libe::SharedPtr<libe::Panel>& m_owner;
        const libe::SharedPtr<libe::Widget>& m_candidate;
        bool& m_rejected;
    };

}

#if defined(LIBE_TEST_SUITE)
int RunWidgetTests()
#else
int main()
#endif
{
    static_assert(!std::is_copy_constructible_v<libe::Widget>);
    static_assert(!std::is_move_constructible_v<libe::Panel>);
    static_assert(std::is_same_v<decltype(std::declval<const libe::Panel&>().GetChild(0)), const libe::Widget*>);

    const auto block = libe::MakeShared<libe::ColorBlock>(12, 16, std::array<float, 4>
    {
        0.25f, 0.5f, 1.0f, 1.0f,
    });
    const libe::Object& managedBlock = *block;
    Require(managedBlock.GetType() == libe::ColorBlock::StaticType());
    Require(libe::Panel::StaticType()->GetBaseType() == libe::Widget::StaticType());
    Require(libe::ColorBlock::StaticType()->GetAssembly()->GetName() == libe::String(u"libe.Slate"));
    const auto rectangle = block->Paint(4, 8);
    Require(rectangle.X == 4 && rectangle.Y == 8 && rectangle.Width == 12 && rectangle.Height == 16);
    Require(rectangle.Color[0] == 0.25f && rectangle.Color[3] == 1.0f);
    const auto translucent = libe::MakeShared<libe::ColorBlock>(1, 1, std::array<float, 4>
    {
        1.0f, 0.0f, 0.0f, 0.5f,
    });
    Require(translucent->Paint(0, 0).Color[3] == 0.5f);
    try
    {
        const auto invalid = libe::MakeShared<libe::ColorBlock>(0, 1, std::array<float, 4>
        {
            1.0f, 1.0f, 1.0f, 0.5f,
        });
        throw std::runtime_error("Zero-sized block accepted.");
    }
    catch (const std::invalid_argument&)
    {
    }

    const auto outline = std::make_shared<libe::GlyphOutline>(libe::GlyphOutline
    {
        .PixelHeight = 16,
        .Bounds =
        {
            -0.03f, -0.71f, 0.5f, 0,
        },
        .Curves =
        {
            libe::GlyphCurve
            {
                .Start =
                {
                    0, 0,
                },
                .Control =
                {
                    0, 0.5f,
                },
                .End =
                {
                    0, 1,
                },
            },
        },
    });
    const std::array<float, 4> white
    {
        1, 1, 1, 1,
    };
    const auto hinted = libe::MakeShared<libe::GlyphWidget>(outline, 16, white);
    const auto glyphRect = hinted->Paint(10, 20);
    Require(std::abs(glyphRect.SourceBounds[0] * 16 + 2) < 0.0001f);
    Require(std::abs(glyphRect.SourceBounds[1] * 16 + 13) < 0.0001f);
    try
    {
        const auto wrongSize = libe::MakeShared<libe::GlyphWidget>(outline, 24, white);
        throw std::runtime_error("Hinted outline was rescaled.");
    }
    catch (const std::invalid_argument&)
    {
    }

    bool destroyedDetached = false;
    auto root = libe::MakeShared<libe::Panel>();
    auto child = libe::MakeShared<TrackedWidget>(destroyedDetached);
    auto* borrowed = child.Get();
    Require(root->AddChild(child).Get() == borrowed);
    Require(child && root->GetChildCount() == 1 && root->GetChild(0) == borrowed);
    Require(borrowed->GetParent() == root.Get() && root->GetChild(1) == nullptr);
    const auto readOnly = std::as_const(*root).GetChildReference(0);
    libe::WeakPtr<libe::Widget> weak = child;
    Require(readOnly.Get() == borrowed && weak.Lock().Get() == borrowed);

    auto other = libe::MakeShared<libe::Panel>();
    Require(!other->RemoveChild(*borrowed));
    auto detached = root->RemoveChild(*borrowed);
    Require(detached.Get() == borrowed && borrowed->GetParent() == nullptr && root->GetChildCount() == 0);
    other->AddChild(detached);
    other->ClearChildren();
    Require(destroyedDetached && !child && !detached && !readOnly && weak.IsExpired() && other->GetChildCount() == 0);

    libe::SharedPtr<libe::Widget> empty;
    try
    {
        root->AddChild(empty);
        throw std::runtime_error("Null child accepted.");
    }
    catch (const std::invalid_argument&)
    {
    }

    auto ancestor = libe::MakeShared<libe::Panel>();
    auto nested = libe::MakeShared<libe::Panel>();
    ancestor->AddChild(nested);
    try
    {
        nested->AddChild(ancestor);
        throw std::runtime_error("Widget cycle accepted.");
    }
    catch (const std::invalid_argument&)
    {
        Require(ancestor && nested->GetParent() == ancestor.Get());
    }

    try
    {
        other->AddChild(nested);
        throw std::runtime_error("Parented child accepted.");
    }
    catch (const std::invalid_argument&)
    {
        Require(nested->GetParent() == ancestor.Get());
    }

    bool lastDetached = false;
    ancestor->AddChild(libe::MakeShared<TrackedWidget>(lastDetached));
    Require(ancestor->GetChild(1)->Destroy());
    Require(lastDetached && ancestor->GetChildCount() == 1);
    auto grandchild = libe::MakeShared<libe::Widget>();
    nested->AddChild(grandchild);
    {
        auto call = nested.Borrow();
        ancestor.Reset();
        Require(!nested && !grandchild && call->GetParent() == nullptr && call->GetChildCount() == 0);
    }

    bool pinnedDestroyed = false;
    auto pinned = libe::MakeShared<TrackedWidget>(pinnedDestroyed);
    root->AddChild(pinned);
    {
        auto call = pinned.Borrow();
        Require(pinned.Destroy());
        Require(!pinned && !pinnedDestroyed && call->GetParent() == nullptr && root->GetChildCount() == 0);
    }
    Require(pinnedDestroyed);
    try
    {
        pinned->GetParent();
        throw std::logic_error("Destroyed child accepted access.");
    }
    catch (const std::runtime_error&)
    {
    }
    bool legacyDetached = false;
    auto legacyChild = libe::MakeShared<TrackedWidget>(legacyDetached);
    {
        // Legacy stack parents remain supported, but engine ownership defaults to MakeShared.
        libe::Panel legacy;
        legacy.AddChild(legacyChild);
    }
    Require(legacyDetached && !legacyChild);

    auto cleaning = libe::MakeShared<libe::Panel>();
    const auto candidate = libe::MakeShared<libe::Widget>();
    bool cleanupRejected = false;
    cleaning->AddChild(libe::MakeShared<CleanupWidget>(cleaning, candidate, cleanupRejected));
    cleaning.Get()->ClearChildren();
    Require(!cleaning && candidate && candidate->GetParent() == nullptr && cleanupRejected);

    std::cout << "Widget tree checks passed.\n";
    return 0;
}
