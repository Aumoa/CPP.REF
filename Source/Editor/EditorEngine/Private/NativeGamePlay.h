#pragma once

#include <memory>

namespace libe
{
    class Scene;

    class NativeGamePlay final
    {
    public:
        NativeGamePlay();
        ~NativeGamePlay();

        // Returns true when the current publication failed and the previous DLL was used.
        bool Start(Scene& scene);
        void Commit() noexcept;
        void Stop() noexcept;

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
