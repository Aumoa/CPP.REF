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

        // Edit-world metadata stays valid through the authoring session and its undo history.
        const Assembly* GetEditAssembly();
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
