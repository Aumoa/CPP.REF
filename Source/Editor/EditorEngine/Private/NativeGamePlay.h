#pragma once

#include "PlayScene.h"
#include <memory>

namespace libe
{
    class Scene;

    class NativeGamePlay final
    {
    public:
        NativeGamePlay();
        ~NativeGamePlay();

        const Assembly* GetEditAssembly();
        // Pin both DLLs until the workspace has replaced its scene and retired the old type pointers.
        const Assembly* PrepareRefresh();
        void FinishRefresh(bool commit) noexcept;
        SharedPtr<Scene> Start(const Scene& source, String& unsupportedType, ScriptActorFactory* factory,
            bool& usedPrevious);
        void Commit() noexcept;
        void Stop() noexcept;

    private:
        struct State;
        State& GetState();
        std::unique_ptr<State> m_state;
    };
}
