#include "RhiDevice.h"
#include "PlatformApplication.h"

#include <iostream>
#include <stdexcept>

namespace
{
    void Require(bool condition)
    {
        if (!condition)
        {
            throw std::runtime_error("Metal device lifecycle check failed.");
        }
    }

    template<typename Exception, typename Action>
    void RequireThrows(Action action)
    {
        try
        {
            action();
        }
        catch (const Exception&)
        {
            return;
        }

        throw std::runtime_error("Metal device did not reject an invalid operation.");
    }
}

int main(int argc, char**)
{
    try
    {
        libe::PlatformApplication application;
        if (argc > 1)
        {
            application.OpenWindow(libe::WindowDesc
            {
            });
        }

        libe::RhiDevice device;
        Require(!device.IsInitialized());
        RequireThrows<std::logic_error>([&]()
        {
            (void)device.GetInfo();
        });
        device.Shutdown();

        const libe::WindowSystem invalidSystems[]
        {
            libe::WindowSystem::Win32,
            libe::WindowSystem::Xlib,
            libe::WindowSystem::Cocoa,
        };
        for (const auto system : invalidSystems)
        {
            RequireThrows<std::invalid_argument>([&]()
            {
                device.Initialize(libe::WindowSurface
                {
                    .System = system,
                });
            });
            Require(!device.IsInitialized());
        }

        for (int iteration = 0; iteration < 3; ++iteration)
        {
            if (argc > 1)
            {
                device.Initialize(application.GetWindowSurface());
            }
            else
            {
                device.Initialize();
            }

            const auto& info = device.GetInfo();
            Require(device.IsInitialized() && info.Api == libe::GraphicsApi::Metal);
            Require(!info.AdapterName.empty() && !info.IsSoftwareAdapter);
            std::cout << info.AdapterName << "; software=" << info.IsSoftwareAdapter << '\n';
            RequireThrows<std::logic_error>([&]()
            {
                device.Initialize();
            });
            Require(device.IsInitialized());
            device.Shutdown();
            device.Shutdown();
            Require(!device.IsInitialized());
            RequireThrows<std::logic_error>([&]()
            {
                (void)device.GetInfo();
            });
        }

        // Exercise RAII destruction with a live device as well as explicit Shutdown.
        device.Initialize();
        std::cout << "METAL_DEVICE_PASS\n";
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
