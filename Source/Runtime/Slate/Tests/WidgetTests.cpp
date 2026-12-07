#include "Button.h"
#include "CanvasPanel.h"
#include "CheckBox.h"
#include "Slider.h"
#include "Spacer.h"
#include "ColorBlock.h"
#include "GlyphWidget.h"
#include "HorizontalBox.h"
#include "IntSlider.h"
#include "KeyboardState.h"
#include "Overlay.h"
#include "Panel.h"
#include "ScrollBox.h"
#include "SizeBox.h"
#include "Splitter.h"
#include "UniformGridPanel.h"
#include "VerticalBox.h"
#include "WeakPtr.h"
#include "WrapBox.h"
#include <cmath>
#include <iostream>
#include <format>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace
{
    void Require(bool value, std::source_location location = std::source_location::current())
    {
        if (!value)
        {
            std::cerr << std::format("Widget check failed at line {}.\n", location.line());
            throw std::runtime_error(std::format("Widget check failed at line {}.", location.line()));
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
                m_owner->AddChild(m_candidate.AsRef());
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

    class LayoutProbe final : public libe::Widget
    {
    public:
        int Measures = 0;
        int Arrangements = 0;

    protected:
        virtual libe::SlateSize MeasureContent() noexcept override
        {
            ++Measures;
            return libe::SlateSize
            {
                10, 10,
            };
        }

        virtual void ArrangeChildren(const libe::SlateRect&) noexcept override
        {
            ++Arrangements;
        }
    };

    class PaintProbe final : public libe::Panel
    {
    public:
        mutable int Paints = 0;
        mutable bool Fail = false;
        mutable bool InvalidateDuringPaint = false;
        float Red = 0;

        virtual void Paint(libe::SlatePaintContext& context) const override
        {
            ++Paints;
            context.AddRect(GetGeometry(), libe::SlateRect
            {
                0, 0, 20, 20,
            }, libe::SlateColorRect
            {
                .Color =
                {
                    Red, 0, 0, 1,
                },
            });
            if (Fail)
            {
                throw std::runtime_error("Expected paint failure.");
            }
            if (InvalidateDuringPaint)
            {
                InvalidateDuringPaint = false;
                InvalidatePaint();
            }
        }

    protected:
        virtual void ArrangeChildren(const libe::SlateRect& bounds) noexcept override
        {
            for (std::size_t index = 0; index < GetChildCount(); ++index)
            {
                GetChild(index)->Arrange(bounds);
            }
        }
    };

    void TestPaintCache()
    {
        using namespace libe;
        const auto root = MakeShared<PaintProbe>();
        const auto first = MakeShared<PaintProbe>();
        const auto second = MakeShared<PaintProbe>();
        first->Red = 0.2f;
        second->Red = 0.4f;
        root->AddChild(first);
        root->AddChild(second);
        const SlateRect bounds
        {
            0, 0, 100, 100,
        };
        root->Arrange(bounds);
        std::vector<SlateColorRect> draws;
        SlatePaintContext context(draws, bounds);
        root->PaintTree(context);
        Require(draws.size() == 3 && !root->HasPendingPaint());
        draws.clear();
        root->PaintTree(context);
        Require(root->Paints == 1 && first->Paints == 1 && second->Paints == 1);
        first->Red = 0.6f;
        first->InvalidatePaint();
        Require(root->HasPendingPaint());
        draws.clear();
        root->PaintTree(context);
        Require(root->Paints == 1 && first->Paints == 2 && second->Paints == 1);
        Require(draws.size() == 3 && draws[1].Color[0] == 0.6f && draws[2].Color[0] == 0.4f);
        auto faded = context.WithOpacity(0.5f);
        draws.clear();
        root->PaintTree(faded);
        Require(root->Paints == 2 && second->Paints == 2 && draws[2].Color[3] == 0.5f);
        auto clipped = faded.WithClip(SlateRect
        {
            5, 5, 10, 10,
        });
        draws.clear();
        root->PaintTree(clipped);
        Require(draws[1].X == 5 && draws[1].Width == 10);
        first->Fail = true;
        first->InvalidatePaint();
        try
        {
            root->PaintTree(clipped);
            Require(false);
        }
        catch (const std::runtime_error&)
        {
            Require(root->HasPendingPaint());
        }
        first->Fail = false;
        draws.clear();
        root->PaintTree(clipped);
        Require(!root->HasPendingPaint());
        first->InvalidateDuringPaint = true;
        first->InvalidatePaint();
        draws.clear();
        root->PaintTree(clipped);
        Require(root->HasPendingPaint());
        draws.clear();
        root->PaintTree(clipped);
        Require(!root->HasPendingPaint());
        const auto retained = root->RemoveChild(*first);
        root->AddChild(retained.AsRef());
        root->Arrange(bounds);
        draws.clear();
        root->PaintTree(context);
        Require(draws.size() == 3 && draws[1].Color[0] == 0.4f && draws[2].Color[0] == 0.6f);
        first->Destroy();
        root->Arrange(bounds);
        draws.clear();
        root->PaintTree(context);
        Require(draws.size() == 2 && draws[1].Color[0] == 0.4f);
        auto geometry = root->GetGeometry();
        geometry.Scale = 2;
        root->ArrangeGeometry(geometry);
        draws.clear();
        root->PaintTree(context);
        Require(draws[1].Width == 40);
    }

    void TestGeometry()
    {
        using namespace libe;
        const auto root = MakeShared<Overlay>();
        const std::array<float, 4> white
        {
            1, 1, 1, 1,
        };
        const auto block = MakeShared<ColorBlock>(20, 10, white);
        root->AddChild(block);
        SlateGeometry geometry
        {
            .LocalSize =
            {
                40, 20,
            },
            .Origin =
            {
                -10, 10,
            },
            .Scale = 2,
            .ClipRect =
            {
                0, 0, 100, 100,
            },
        };
        root->ArrangeGeometry(geometry);
        Require(block->GetGeometry().RootToLocal(SlatePoint
        {
            10, 20,
        }) == SlatePoint
        {
            10, 5,
        });
        Require(!block->ContainsPoint(-1, 15) && block->ContainsPoint(0, 15));
        std::vector<SlateColorRect> draws;
        SlatePaintContext context(draws, geometry.ClipRect);
        block->Paint(context);
        Require(draws.size() == 1 && draws[0].X == 0 && draws[0].Width == 30);
        Require(draws[0].SourceBounds[0] == 0.25f);
        geometry.Scale = 1;
        root->ArrangeGeometry(geometry);
        draws.clear();
        block->Paint(context);
        Require(draws.size() == 1 && draws[0].Width == 10);
        Require(draws[0].SourceBounds[0] == 0.5f);
        root->InvalidateLayout();
        root->Arrange(root->GetBounds());
        Require(block->GetGeometry().Scale == 1);

        const auto splitter = MakeShared<Splitter>();
        splitter->AddChild(MakeShared<Widget>());
        splitter->AddChild(MakeShared<Widget>());
        geometry.LocalSize = SlateSize
        {
            104, 20,
        };
        geometry.Origin = SlatePoint
        {
            10, 10,
        };
        geometry.Scale = 2;
        geometry.ClipRect = SlateRect
        {
            0, 0, 300, 100,
        };
        splitter->ArrangeGeometry(geometry);
        Require(splitter->BeginDrag(112, 20));
        Require(splitter->DragTo(132, 20));
        Require(std::abs(splitter->GetChild(0)->GetBounds().Width - 60) < 0.001f);
        Require(splitter->GetGeometry().Scale == 2);
        splitter->CancelDrag();
        Require(splitter->GetChild(0)->GetBounds().Width == 50);
        geometry.ClipRect.Width = 80;
        splitter->ArrangeGeometry(geometry);
        Require(!splitter->BeginDrag(112, 20));
    }

    class ClickProbe final : public libe::Button
    {
    public:
        int Clicks = 0;
        virtual void OnClicked() override
        {
            ++Clicks;
        }
    };

    class SliderProbe final : public libe::Slider
    {
    public:
        int Changes = 0;
        virtual void OnValueChanged(float) override
        {
            ++Changes;
        }
    };

    class IntSliderProbe final : public libe::IntSlider
    {
    public:
        int Changes = 0;

        virtual void OnValueChanged(int) override
        {
            ++Changes;
        }
    };

    void TestControls()
    {
        using namespace libe;
        const auto button = MakeShared<ClickProbe>();
        const auto content = MakeShared<Spacer>();
        content->SetSize(40, 16);
        button->AddChild(content);
        Require(button->Measure() == SlateSize(56, 24));
        SlateGeometry geometry
        {
            .LocalSize =
            {
                100, 24,
            },
            .Origin =
            {
                20, 10,
            },
            .Scale = 2,
            .ClipRect =
            {
                20, 10, 160, 48,
            },
        };
        button->ArrangeGeometry(geometry);
        Require(content->GetBounds() == SlateRect(8, 4, 84, 16));
        Require(!button->BeginPress(190, 20)); // Clipped, though inside the allocation.
        Require(button->BeginPress(30, 20));
        button->MovePointer(300, 20);
        Require(!button->EndPress(300, 20) && button->Clicks == 0);
        Require(button->BeginPress(30, 20));
        button->MovePointer(300, 20);
        button->MovePointer(30, 20);
        Require(button->EndPress(30, 20) && button->Clicks == 1);
        Require(button->BeginPress(30, 20));
        button->CancelPress();
        Require(!button->EndPress(30, 20) && button->Clicks == 1);
        Require(button->BeginPress(30, 20));
        button->SetEnabled(false);
        Require(!button->IsPressed() && !button->Activate());
        button->SetEnabled(true);

        std::vector<SlateColorRect> draws;
        SlatePaintContext context(draws, geometry.ClipRect);
        button->PaintTree(context);
        Require(!button->HasPendingPaint());
        button->MovePointer(30, 20);
        Require(button->HasPendingPaint());
        const auto checkBox = MakeShared<CheckBox>();
        Require(checkBox->Activate() && checkBox->IsChecked());
        checkBox->SetChecked(false);
        checkBox->SetEnabled(false);
        Require(!checkBox->Activate() && !checkBox->IsChecked());

        const auto slider = MakeShared<SliderProbe>();
        slider->ArrangeGeometry(geometry);
        slider->SetValue(0.25f);
        Require(slider->Changes == 0);
        Require(slider->BeginDrag(120, 20) && slider->GetValue() == 0.5f);
        Require(slider->DragTo(500, 20) && slider->GetValue() == 1);
        slider->CancelDrag();
        Require(slider->GetValue() == 0.25f && slider->Changes == 3);
        Require(!slider->DragTo(100, 20));
        Require(slider->BeginDrag(30, 20));
        slider->EndDrag();
        slider->SetEnabled(false);
        Require(!slider->BeginDrag(30, 20));
        slider->PaintTree(context);
        Require(!slider->HasPendingPaint());
        slider->SetValue(0.75f);
        Require(slider->HasPendingPaint());
        slider->SetEnabled(true);
        slider->SetRange(-1, 1, 0.25f);
        slider->SetValue(-0.61f);
        Require(slider->GetValue() == -0.5f);
        slider->OnKey(static_cast<int>(Key::Right), true);
        Require(slider->GetValue() == -0.25f);
        slider->SetRange(0.1f, 0.3f, 0.2f);
        slider->OnKey(static_cast<int>(Key::End), true);
        slider->OnKey(static_cast<int>(Key::Left), true);
        Require(slider->GetValue() == 0.1f);

        const auto intSlider = MakeShared<IntSliderProbe>();
        intSlider->ArrangeGeometry(geometry);
        intSlider->SetRange(0, 10, 3);
        intSlider->SetValue(3);
        Require(intSlider->BeginDrag(120, 20) && intSlider->GetValue() == 6 && intSlider->Changes == 1);
        Require(intSlider->DragTo(123, 20) && intSlider->Changes == 1);
        intSlider->CancelDrag();
        Require(intSlider->GetValue() == 3 && intSlider->Changes == 2);
        intSlider->OnKey(static_cast<int>(Key::End), true);
        Require(intSlider->GetValue() == 10);
        intSlider->OnKey(static_cast<int>(Key::Left), true);
        Require(intSlider->GetValue() == 9);
        intSlider->SetRange(std::numeric_limits<int>::min(), std::numeric_limits<int>::max(), 1);
        intSlider->SetValue(std::numeric_limits<int>::max());
        intSlider->OnKey(static_cast<int>(Key::Left), true);
        Require(intSlider->GetValue() == std::numeric_limits<int>::max() - 1);

        const auto border = MakeShared<Border>();
        border->SetPadding(5, 6);
        auto detached = button->DetachChild(content);
        border->AddChild(detached.AsRef());
        Require(border->Measure() == SlateSize(50, 28));
        border->Arrange(SlateRect
        {
            0, 0, 4, 4,
        });
        Require(content->GetBounds() == SlateRect(2, 2, 0, 0));
        content->SetSize(60, 20);
        Require(border->HasPendingLayout() && border->Measure() == SlateSize(70, 32));
    }

    void TestPanelSlots()
    {
        using namespace libe;
        const auto makeSpacer = [](float width, float height)
        {
            const auto widget = MakeShared<Spacer>();
            widget->SetSize(width, height);
            return widget;
        };

        const auto overlay = MakeShared<Overlay>();
        const auto canvas = MakeShared<CanvasPanel>();
        const auto box = MakeShared<SizeBox>();
        const auto content = makeSpacer(5, 8);
        overlay->AddChild(canvas);
        canvas->AddChild(box);
        box->AddChild(content);
        box->SetSizeOverride(20, -1);
        canvas->SetSlot(box, -4, 6, -1, -1);
        overlay->SetSlot(canvas, SlateAlignment::End, SlateAlignment::Center, 2, 0);
        overlay->Arrange(SlateRect(10, 20, 80, 60));
        Require(canvas->GetBounds() == SlateRect(72, 43, 16, 14));
        Require(content->GetBounds() == SlateRect(68, 49, 20, 8));
        Require(content->GetGeometry().GetVisibleBounds() == SlateRect(72, 49, 16, 8));

        const auto grid = MakeShared<GridPanel>();
        const auto left = makeSpacer(20, 10);
        const auto right = makeSpacer(40, 20);
        const auto spanning = makeSpacer(90, 10);
        grid->AddChild(left);
        grid->AddChild(right);
        grid->AddChild(spanning);
        grid->SetSpacing(4, 2);
        grid->SetSlot(right, 1, 0, 1, 1);
        grid->SetSlot(spanning, 0, 1, 2, 1);
        Require(grid->Measure() == SlateSize(90, 32));
        grid->Arrange(SlateRect(0, 0, 110, 32));
        Require(right->GetBounds() == SlateRect(47, 0, 63, 20));
        Require(spanning->GetBounds() == SlateRect(0, 22, 110, 10));
        const auto replacement = makeSpacer(40, 20);
        Require(grid->ReplaceChild(*right, replacement) == right.AsPtr());
        grid->Arrange(SlateRect(0, 0, 110, 32));
        Require(replacement->GetBounds() == SlateRect(47, 0, 63, 20));

        const auto uniform = MakeShared<UniformGridPanel>();
        grid->RemoveChild(*left);
        uniform->AddChild(left);
        uniform->AddChild(right);
        uniform->SetSlot(right, 1, 0, 1, 1);
        Require(uniform->Measure() == SlateSize(80, 20));
        uniform->Arrange(SlateRect(0, 0, 50, 20));
        Require(right->GetBounds() == SlateRect(25, 0, 25, 20));

        const auto wrap = MakeShared<WrapBox>();
        const auto third = makeSpacer(20, 10);
        wrap->AddChild(makeSpacer(20, 10));
        wrap->AddChild(makeSpacer(20, 10));
        wrap->AddChild(third);
        wrap->SetSpacing(4, 3);
        wrap->SetPreferredWrapExtent(44);
        Require(wrap->Measure() == SlateSize(44, 23));
        wrap->Arrange(SlateRect(0, 0, 43, 40));
        Require(third->GetBounds() == SlateRect(0, 26, 20, 10));

        const auto scroll = MakeShared<ScrollBox>();
        const auto firstRow = makeSpacer(40, 30);
        const auto secondRow = makeSpacer(40, 30);
        scroll->AddChild(firstRow);
        scroll->AddChild(secondRow);
        scroll->Arrange(SlateRect(10, 10, 40, 25));
        Require(scroll->ScrollBy(100) && scroll->GetScrollOffset() == 35);
        scroll->Arrange(SlateRect(10, 10, 40, 25));
        Require(firstRow->GetGeometry().GetVisibleBounds().Height == 0);
        Require(secondRow->GetGeometry().GetVisibleBounds() == SlateRect(10, 10, 40, 25));
        scroll->RemoveChild(*secondRow);
        scroll->Arrange(SlateRect(10, 10, 40, 25));
        Require(scroll->GetScrollOffset() == 5);
    }

    void TestLayout()
    {
        using namespace libe;

        TestControls();
        TestPaintCache();
        TestGeometry();
        TestPanelSlots();

        const auto cached = MakeShared<Overlay>();
        const auto probe = MakeShared<LayoutProbe>();
        cached->AddChild(probe);
        const SlateRect bounds
        {
            0, 0, 100, 100,
        };
        cached->Arrange(bounds);
        cached->Measure();
        cached->Arrange(bounds);
        Require(probe->Measures == 1 && probe->Arrangements == 1);
        probe->InvalidateLayout(Widget::LayoutInvalidation::Arrange);
        cached->Arrange(bounds);
        Require(probe->Measures == 1 && probe->Arrangements == 2);
        probe->InvalidateLayout();
        cached->Arrange(bounds);
        Require(probe->Measures == 2 && probe->Arrangements == 3);
        const std::array<float, 4> color
        {
            1, 1, 1, 1,
        };
        const auto larger = MakeShared<ColorBlock>(200, 20, color);
        cached->AddChild(larger);
        Require(cached->Measure().Width == 200);
        cached->RemoveChild(*larger);
        Require(cached->Measure().Width == 10);

        const auto row = MakeShared<HorizontalBox>();
        const auto column = MakeShared<VerticalBox>();
        const auto overlay = MakeShared<Overlay>();
        const std::array<float, 4> white
        {
            1, 1, 1, 1,
        };
        const auto title = MakeShared<ColorBlock>(20, 8, white);
        const auto sidebar = MakeShared<ColorBlock>(20, 10, white);
        const auto backdrop = MakeShared<ColorBlock>(15, 12, white);
        const auto label = MakeShared<ColorBlock>(4, 16, white);
        const auto details = MakeShared<ColorBlock>(5, 5, white);
        row->SetSpacing(4);
        row->AddChild(sidebar);
        row->AddStretchChild(overlay, 1);
        row->AddStretchChild(details, 3);
        overlay->AddChild(backdrop);
        overlay->AddChild(label);
        column->SetSpacing(2);
        column->AddChild(title);
        column->AddStretchChild(row, 1);

        const auto desired = column->Measure();
        Require(desired.Width == 48 && desired.Height == 26);
        column->Arrange(SlateRect
        {
            10, 20, 108, 60,
        });
        const auto sidebarBounds = sidebar->GetBounds();
        const auto overlayBounds = overlay->GetBounds();
        Require(sidebarBounds.X == 10 && sidebarBounds.Y == 30 && sidebarBounds.Width == 20 && sidebarBounds.Height == 50);
        Require(overlayBounds.X == 34 && overlayBounds.Width == 20 && overlayBounds.Height == 50);
        Require(backdrop->GetBounds() == overlayBounds && label->GetBounds() == overlayBounds);
        Require(details->GetBounds().X == 58 && details->GetBounds().Width == 60);

        row->Arrange(SlateRect
        {
            0, 0, 2, 10,
        });
        Require(sidebar->GetBounds().Width == 0 && overlay->GetBounds().Width == 0);
        Require(details->GetBounds().X == 2 && details->GetBounds().Width == 0);

        const auto splitter = MakeShared<Splitter>();
        splitter->SetRatio(0.3f);
        splitter->SetMinimumSizes(200, 300);
        splitter->AddChild(row->DetachChild(sidebar).AsRef());
        splitter->AddChild(row->DetachChild(details).AsRef());
        Require(!row->DetachChild(sidebar));
        try
        {
            static_cast<Panel&>(*splitter).AddChild(MakeShared<Widget>());
            throw std::runtime_error("Splitter accepted a third child.");
        }
        catch (const std::logic_error&)
        {
            Require(splitter->GetChildCount() == 2);
        }

        const auto splitterSize = splitter->Measure();
        Require(splitterSize.Width == 504 && splitterSize.Height == 10);
        splitter->Arrange(SlateRect
        {
            20, 10, 1004, 100,
        });
        Require(!splitter->BeginDrag(319, 20));
        Require(splitter->BeginDrag(322, 20));
        Require(splitter->DragTo(472, 20));
        Require(sidebar->GetBounds().Width == 450 && details->GetBounds().Width == 550);
        Require(splitter->DragTo(1000, 20));
        Require(sidebar->GetBounds().Width == 700 && details->GetBounds().Width == 300);
        splitter->CancelDrag();
        Require(sidebar->GetBounds().Width == 300 && !splitter->DragTo(1000, 20));

        Require(splitter->BeginDrag(322, 20) && splitter->DragTo(472, 20));
        splitter->EndDrag();
        splitter->Arrange(SlateRect
        {
            20, 10, 2004, 100,
        });
        Require(sidebar->GetBounds().Width == 900);

        splitter->SetHorizontal(false);
        splitter->Arrange(SlateRect
        {
            20, 10, 100, 104,
        });
        const auto handle = splitter->GetHandleBounds();
        Require(sidebar->GetBounds().Height == 40 && details->GetBounds().Height == 60);
        Require(!splitter->BeginDrag(handle.X, handle.Y));

        splitter->SetMinimumSizes(0, 0);
        splitter->Arrange(splitter->GetBounds());
        Require(splitter->BeginDrag(20, 55));
        Require(sidebar->Destroy() && !splitter->DragTo(20, 75));
        splitter->Arrange(splitter->GetBounds());
        Require(details->GetBounds() == splitter->GetBounds());
        Require(splitter->GetHandleBounds().Height == 0);
    }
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
    const libe::SharedPtr<libe::GlyphWidget> hinted = libe::MakeShared<libe::GlyphWidget>(outline, 16, white);
    const auto glyphRect = hinted->Paint(10, 20);
    Require(std::abs(glyphRect.SourceBounds[0] * 16 + 2) < 0.0001f);
    Require(std::abs(glyphRect.SourceBounds[1] * 16 + 13) < 0.0001f);
    try
    {
        const libe::SharedPtr<libe::GlyphWidget> wrongSize = libe::MakeShared<libe::GlyphWidget>(outline, 24, white);
        throw std::runtime_error("Hinted outline was rescaled.");
    }
    catch (const std::invalid_argument&)
    {
    }

    static_assert(std::is_same_v<decltype(std::declval<libe::Panel&>().AddChild(
        std::declval<const libe::SharedRef<libe::Widget>&>())), libe::SharedRef<libe::Widget>>);

    bool destroyedDetached = false;
    libe::SharedPtr<libe::Panel> root = libe::MakeShared<libe::Panel>();
    libe::SharedPtr<TrackedWidget> child = libe::MakeShared<TrackedWidget>(destroyedDetached);
    auto* borrowed = child.Get();
    Require(root->AddChild(child.AsRef()).Get() == borrowed);
    Require(child && root->GetChildCount() == 1 && root->GetChild(0) == borrowed);
    Require(borrowed->GetParent() == root.Get() && root->GetChild(1) == nullptr);
    const auto readOnly = std::as_const(*borrowed).AsRef();
    libe::WeakPtr<libe::Widget> weak = child;
    Require(readOnly.Get() == borrowed && weak.Lock().Get() == borrowed);

    libe::SharedPtr<libe::Panel> other = libe::MakeShared<libe::Panel>();
    Require(!other->RemoveChild(*borrowed));
    auto detached = root->RemoveChild(*borrowed);
    Require(detached.Get() == borrowed && borrowed->GetParent() == nullptr && root->GetChildCount() == 0);
    other->AddChild(detached.AsRef());
    other->ClearChildren();
    Require(destroyedDetached && !child && !detached && !readOnly && weak.IsExpired() && other->GetChildCount() == 0);

    libe::SharedPtr<libe::Panel> ancestor = libe::MakeShared<libe::Panel>();
    libe::SharedPtr<libe::Panel> nested = libe::MakeShared<libe::Panel>();
    ancestor->AddChild(nested.AsRef());
    try
    {
        nested->AddChild(ancestor.AsRef());
        throw std::runtime_error("Widget cycle accepted.");
    }
    catch (const std::invalid_argument&)
    {
        Require(ancestor && nested->GetParent() == ancestor.Get());
    }

    try
    {
        other->AddChild(nested.AsRef());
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
    libe::SharedPtr<libe::Widget> grandchild = libe::MakeShared<libe::Widget>();
    nested->AddChild(grandchild.AsRef());
    {
        auto call = nested.Borrow();
        ancestor.Reset();
        Require(!nested && !grandchild && call->GetParent() == nullptr && call->GetChildCount() == 0);
    }

    bool pinnedDestroyed = false;
    libe::SharedPtr<TrackedWidget> pinned = libe::MakeShared<TrackedWidget>(pinnedDestroyed);
    root->AddChild(pinned.AsRef());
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
    libe::SharedPtr<TrackedWidget> legacyChild = libe::MakeShared<TrackedWidget>(legacyDetached);
    {
        // Legacy stack parents remain supported, but engine ownership defaults to MakeShared.
        libe::Panel legacy;
        legacy.AddChild(legacyChild.AsRef());
    }
    Require(legacyDetached && !legacyChild);

    libe::SharedPtr<libe::Panel> cleaning = libe::MakeShared<libe::Panel>();
    const libe::SharedPtr<libe::Widget> candidate = libe::MakeShared<libe::Widget>();
    bool cleanupRejected = false;
    cleaning->AddChild(libe::MakeShared<CleanupWidget>(cleaning, candidate, cleanupRejected));
    cleaning.Get()->ClearChildren();
    Require(!cleaning && candidate && candidate->GetParent() == nullptr && cleanupRejected);

    TestLayout();
    std::cout << "Widget tree and layout checks passed.\n";
    return 0;
}
