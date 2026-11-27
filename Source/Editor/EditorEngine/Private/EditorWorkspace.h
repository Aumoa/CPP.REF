#pragma once

#include "TextBlock.h"
#include "EditorWorkspace.generated.h"

namespace libe
{
    class Engine;

    LIBECLASS()
    class EditorRegion final : public Widget
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        void Configure(int kind, float desiredHeight);
        bool IsViewport() const noexcept;
        void Prepare(const Engine& engine);
        void Paint(std::vector<SlateColorRect>& draws) const;

    protected:
        virtual SlateSize MeasureContent() noexcept override;

    private:
        enum class Kind
        {
            Toolbar,
            Scene,
            Viewport,
            Details,
        };

        Kind m_kind = Kind::Viewport;
        float m_desiredHeight = 0;
        SharedPtr<TextBlock> m_label;
    };

    LIBECLASS()
    class EditorWorkspace final : public Object
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        void Install(const SharedRef<Widget>& root, const SharedRef<EditorRegion>& viewport);
    };

    void ConfigureEditorWorkspace(Engine& engine);
}
