#pragma once

namespace libe
{
    class Renderer
    {
    public:
        Renderer() noexcept = default;
        virtual ~Renderer() noexcept = default;
        Renderer(const Renderer&) = delete;
        Renderer& operator=(const Renderer&) = delete;
        Renderer(Renderer&&) = delete;
        Renderer& operator=(Renderer&&) = delete;

        virtual void Shutdown() noexcept = 0;
    };
}
