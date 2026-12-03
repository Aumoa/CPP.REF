#pragma once

#include "EditorWindow.h"
#include "ListView.h"
#include "RenderSettingsWindow.generated.h"

namespace libe
{
    class Engine;

    LIBECLASS()
    class RenderSettingsWindow final : public EditorWindow
    {
        GENERATED_BODY()

    public:
        RenderSettingsWindow(Engine& engine, std::shared_ptr<FontFace> font);
        SharedRef<Widget> CreateContent();
        void Click(float x, float y);
        bool Scroll(float vertical) noexcept;

    private:
        void Refresh();
        Engine& m_engine;
        SharedRef<ListView> m_options;
    };
}
