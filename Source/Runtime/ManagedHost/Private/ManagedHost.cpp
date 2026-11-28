#include "PlatformDefines.h"
#include "ManagedHost.h"
#include "PlatformLibrary.h"
#include "PlatformProcess.h"
#include <coreclr_delegates.h>
#include <hostfxr.h>
#include <nethost.h>
#include <array>
#include <cstdlib>
#include <format>
#include <string>
#include <stdexcept>
#include <vector>

namespace libe
{
    namespace
    {
        void Check(int status, const char* operation)
        {
            if (status < 0)
            {
                throw std::runtime_error(std::format("{} failed (0x{:08x}).", operation, static_cast<uint32_t>(status)));
            }
        }

        struct Host
        {
            std::filesystem::path Root;
            PlatformLibrary Library;
            hostfxr_initialize_for_runtime_config_fn Initialize;
            hostfxr_get_runtime_delegate_fn GetDelegate;
            hostfxr_close_fn Close;

            explicit Host(const std::filesystem::path& path)
                : Root(path.parent_path().parent_path().parent_path().parent_path())
                , Library(path)
                , Initialize(reinterpret_cast<hostfxr_initialize_for_runtime_config_fn>(Library.GetSymbol("hostfxr_initialize_for_runtime_config")))
                , GetDelegate(reinterpret_cast<hostfxr_get_runtime_delegate_fn>(Library.GetSymbol("hostfxr_get_runtime_delegate")))
                , Close(reinterpret_cast<hostfxr_close_fn>(Library.GetSymbol("hostfxr_close")))
            {
            }
        };

        Host& GetHost()
        {
            // The CLR does not support unloading its native libraries. Retain this loader
            // reference until process exit, independently of engine/session restarts.
            static Host* const host = []
            {
                const auto directory = PlatformProcess::GetExecutablePath().parent_path();
#if PLATFORM_WINDOWS
                const auto name = "nethost.dll";
#elif PLATFORM_MACOS
                const auto name = "libnethost.dylib";
#else
                const auto name = "libnethost.so";
#endif
                const PlatformLibrary nethost(directory / name);
                using GetPath = int (NETHOST_CALLTYPE *)(char_t*, size_t*, const get_hostfxr_parameters*);
                const auto getPath = reinterpret_cast<GetPath>(nethost.GetSymbol("get_hostfxr_path"));
                size_t size = 0;
                const get_hostfxr_parameters* parameters = nullptr;
#if !PLATFORM_WINDOWS
                const auto* home = std::getenv("HOME");
                const auto localRoot = home != nullptr ? std::filesystem::path(home) / ".dotnet" : std::filesystem::path();
                const get_hostfxr_parameters local
                {
                    sizeof(get_hostfxr_parameters), nullptr, localRoot.c_str(),
                };
                const auto runtimes = localRoot / "shared" / "Microsoft.NETCore.App";
                if (std::getenv("DOTNET_ROOT") == nullptr && std::getenv("DOTNET_ROOT_X64") == nullptr &&
                    !localRoot.empty() && std::filesystem::is_directory(runtimes))
                {
                    for (const auto& runtime : std::filesystem::directory_iterator(runtimes))
                    {
                        if (runtime.is_directory() && runtime.path().filename().string().starts_with("11."))
                        {
                            parameters = &local;
                            break;
                        }
                    }
                }
#endif
                getPath(nullptr, &size, parameters);
                if (size == 0)
                {
                    throw std::runtime_error("The installed .NET host could not be located. Install .NET 11 or set DOTNET_ROOT.");
                }

                std::vector<char_t> path(size);
                Check(getPath(path.data(), &size, parameters), "get_hostfxr_path");
                return new Host(std::filesystem::path(path.data()));
            }();
            return *host;
        }
    }

    int RunManagedApplication(const ManagedApplicationDesc& desc, const NativeObjectApi& objects,
        NativeApplicationRun run, void* context, std::span<const char* const> arguments)
    {
        const auto directory = PlatformProcess::GetExecutablePath().parent_path().parent_path() / "Managed";
        const auto assembly = directory / (std::string(desc.AssemblyName) + ".dll");
        const auto configuration = directory / (std::string(desc.AssemblyName) + ".runtimeconfig.json");
        auto& host = GetHost();
        hostfxr_handle handle = nullptr;
        const hostfxr_initialize_parameters parameters
        {
            sizeof(hostfxr_initialize_parameters), nullptr, host.Root.c_str(),
        };
        const auto initialized = host.Initialize(configuration.c_str(), &parameters, &handle);
        if (initialized < 0)
        {
            if (handle != nullptr)
            {
                host.Close(handle);
            }
            Check(initialized, "hostfxr_initialize_for_runtime_config");
        }

        void* loader = nullptr;
        const auto delegated = host.GetDelegate(handle, hdt_load_assembly_and_get_function_pointer, &loader);
        host.Close(handle);
        Check(delegated, "hostfxr_get_runtime_delegate");
        const auto load = reinterpret_cast<load_assembly_and_get_function_pointer_fn>(loader);
        const std::filesystem::path type("libe.Generated.ApplicationEntry, " + std::string(desc.AssemblyName));
        const std::filesystem::path method("Run");
        void* address = nullptr;
        Check(load(assembly.c_str(), type.c_str(), method.c_str(), UNMANAGEDCALLERSONLY_METHOD, nullptr, &address),
            "load_assembly_and_get_function_pointer");

        using Entry = int32_t (*)(const NativeObjectApi*, NativeApplicationRun, void*, char*, int32_t, const char* const*, int32_t);
        std::array<char, 4096> error
        {
        };
        const auto result = reinterpret_cast<Entry>(address)(&objects, run, context, error.data(), static_cast<int32_t>(error.size()),
            arguments.data(), static_cast<int32_t>(arguments.size()));
        if (error[0] != '\0')
        {
            throw std::runtime_error(error.data());
        }

        return result;
    }
}
