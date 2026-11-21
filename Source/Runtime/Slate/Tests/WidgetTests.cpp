#include "ColorBlock.h"
#include "GlyphWidget.h"
#include <cmath>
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

    const libe::ColorBlock block(12, 16, std::array<float, 4>
    {
        0.25f, 0.5f, 1.0f, 1.0f,
    });
    const libe::Object& managedBlock = block;
    Require(managedBlock.GetType() == libe::ColorBlock::StaticType());
    Require(libe::Panel::StaticType()->GetBaseType() == libe::Widget::StaticType());
    Require(libe::ColorBlock::StaticType()->GetAssembly()->GetName() == libe::String(u"libe.Slate"));
    const auto rectangle = block.Paint(4, 8);
    Require(rectangle.X == 4 && rectangle.Y == 8 && rectangle.Width == 12 && rectangle.Height == 16);
    Require(rectangle.Color[0] == 0.25f && rectangle.Color[3] == 1.0f);
    const libe::ColorBlock translucent(1, 1, std::array<float, 4>
    {
        1.0f, 0.0f, 0.0f, 0.5f,
    });
    Require(translucent.Paint(0, 0).Color[3] == 0.5f);
    try
    {
        libe::ColorBlock invalid(0, 1, std::array<float, 4>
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
    const libe::GlyphWidget hinted(outline, 16, white);
    const auto glyphRect = hinted.Paint(10, 20);
    Require(std::abs(glyphRect.SourceBounds[0] * 16 + 2) < 0.0001f);
    Require(std::abs(glyphRect.SourceBounds[1] * 16 + 13) < 0.0001f);
    try
    {
        libe::GlyphWidget wrongSize(outline, 24, white);
        throw std::runtime_error("Hinted outline was rescaled.");
    }
    catch (const std::invalid_argument&)
    {
    }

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
