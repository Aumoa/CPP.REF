#include "NativeGamePlay.h"

#if defined(LIBE_NATIVE_GAME_MODULE_ID)
#include "NativeGameModule.h"
#include "PlatformLibrary.h"
#include "PlatformProcess.h"
#include "Scene.h"

#pragma push_macro("TEXT")
#undef TEXT
#include <Windows.h>
#include <bcrypt.h>
#pragma pop_macro("TEXT")

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#define LIBE_STRINGIZE_NATIVE_GAME_MODULE(id) #id
#define LIBE_NATIVE_GAME_MODULE_NAME(id) LIBE_STRINGIZE_NATIVE_GAME_MODULE(id)

namespace libe
{
    namespace
    {
        constexpr std::string_view kModuleId = LIBE_NATIVE_GAME_MODULE_NAME(LIBE_NATIVE_GAME_MODULE_ID);

        std::string ReadLine(const std::filesystem::path& path)
        {
            std::ifstream file(path);
            std::string line;
            if (!std::getline(file, line))
            {
                throw std::runtime_error("Could not read the native game DLL publication.");
            }
            return line;
        }

        std::string HashExecutable(const std::filesystem::path& path)
        {
            const auto length = std::filesystem::file_size(path);
            if (length > (std::numeric_limits<ULONG>::max)())
            {
                throw std::runtime_error("The editor executable is too large to verify its game DLL.");
            }
            std::vector<unsigned char> bytes(static_cast<std::size_t>(length));
            std::ifstream file(path, std::ios::binary);
            if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(length)))
            {
                throw std::runtime_error("Could not read the editor executable to verify its game DLL.");
            }
            std::array<unsigned char, 32> digest{};
            if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, bytes.data(),
                static_cast<ULONG>(bytes.size()), digest.data(), static_cast<ULONG>(digest.size())) < 0)
            {
                throw std::runtime_error("Could not verify the editor executable for the native game DLL.");
            }
            constexpr std::string_view digits = "0123456789ABCDEF";
            std::string result;
            result.reserve(digest.size() * 2);
            for (const auto byte : digest)
            {
                result.push_back(digits[byte >> 4]);
                result.push_back(digits[byte & 15]);
            }
            return result;
        }

        std::filesystem::path ReadPublication(const std::filesystem::path& directory)
        {
            const auto relative = ReadLine(directory / "current.txt");
            const std::string suffix = "/" + std::string(kModuleId) + ".dll";
            if (relative.size() != 32 + suffix.size() || !relative.ends_with(suffix) ||
                relative.substr(0, 32).find_first_not_of("0123456789abcdef") != std::string::npos)
            {
                throw std::runtime_error("Invalid native game DLL publication path.");
            }
            return directory / relative;
        }

        class Module final
        {
        public:
            explicit Module(std::filesystem::path path)
                : m_path(std::move(path))
                , m_library(std::make_unique<PlatformLibrary>(m_path))
            {
                const auto getApi = reinterpret_cast<GetNativeGameModuleApi>(
                    m_library->GetSymbol("LibeGetNativeGameModuleApi"));
                const auto* api = getApi(kNativeGameModuleAbi);
                if (api == nullptr || api->CreateActors == nullptr)
                {
                    throw std::runtime_error("The native game DLL does not support this editor's module ABI.");
                }
                m_createActors = api->CreateActors;
            }

            ~Module()
            {
                Stop();
                if (!CanUnload())
                {
                    // Shutdown has no later safe point. Keep code mapped for any remaining borrow.
                    static_cast<void>(m_library.release());
                }
            }

            const std::filesystem::path& GetPath() const noexcept
            {
                return m_path;
            }

            void Start(Scene& scene)
            {
                try
                {
                    m_createActors(NativeGameContext{this, &AddActor});
                    for (const auto& actor : m_actors)
                    {
                        scene.AddActor(actor.Value.AsRef());
                    }
                    return;
                }
                catch (const std::exception& error)
                {
                    std::fprintf(stderr, "Native game actor creation failed: %s\n", error.what());
                }
                catch (...)
                {
                    std::fputs("Native game actor creation failed.\n", stderr);
                }
                // Destroy any exception from game code while its module is still loaded.
                Stop();
                throw std::runtime_error("The native game DLL could not create its Play actors.");
            }

            void Stop() noexcept
            {
                for (const auto& actor : m_actors)
                {
                    actor.Value.Destroy();
                }
                std::erase_if(m_actors, [](const auto& actor)
                {
                    return actor.Referencer->HasFinishedDestruction();
                });
            }

            bool CanUnload() const noexcept
            {
                return m_actors.empty();
            }

        private:
            static void AddActor(void* userData, const SharedRef<Actor>& actor)
            {
                if (!actor || actor->GetScene() != nullptr)
                {
                    throw std::invalid_argument("A native game module must submit a live, detached Actor.");
                }
                auto& self = *static_cast<Module*>(userData);
                self.m_actors.push_back({actor.AsPtr(), actor->GetReferencer()});
            }

            struct RetainedActor
            {
                SharedPtr<Actor> Value;
                const ObjectReferencer* Referencer;
            };

            std::filesystem::path m_path;
            std::unique_ptr<PlatformLibrary> m_library;
            decltype(NativeGameModuleApi::CreateActors) m_createActors = nullptr;
            std::vector<RetainedActor> m_actors;
        };
    }

    struct NativeGamePlay::State
    {
        explicit State(const std::filesystem::path& executable)
            : Publication(executable.parent_path().parent_path() / "NativeGame" / kModuleId)
            , HostHash(HashExecutable(executable))
        {
        }

        std::filesystem::path Publication;
        std::string HostHash;
        std::unique_ptr<Module> Active;
        std::unique_ptr<Module> Pending;
        std::filesystem::path FailedStartup;
    };

    bool NativeGamePlay::Start(Scene& scene)
    {
        if (!m_state)
        {
            m_state = std::make_unique<State>(PlatformProcess::GetExecutablePath());
        }
        auto& active = m_state->Active;
        auto& pending = m_state->Pending;
        Stop();
        if ((active && !active->CanUnload()) || (pending && !pending->CanUnload()))
        {
            throw std::runtime_error("The previous native game DLL still has an active Actor borrow.");
        }
        if (pending)
        {
            // The previous BeginPlay failed. Its exception has unwound before this safe point.
            m_state->FailedStartup = pending->GetPath();
            pending.reset();
        }
        bool fallback = false;
        try
        {
            auto path = ReadPublication(m_state->Publication);
            fallback = active && path == m_state->FailedStartup;
            if (!fallback && (!active || active->GetPath() != path))
            {
                if (ReadLine(path.parent_path() / "host.sha256") != m_state->HostHash)
                {
                    throw std::runtime_error("The native game DLL was built for a different editor executable.");
                }
                auto candidate = std::make_unique<Module>(std::move(path));
                candidate->Start(scene);
                pending = std::move(candidate);
                return false;
            }
        }
        catch (const std::exception& error)
        {
            if (!active)
            {
                throw;
            }
            std::fprintf(stderr, "Native game DLL update failed, using the previous version: %s\n", error.what());
            fallback = true;
        }
        active->Start(scene);
        return fallback;
    }

    void NativeGamePlay::Commit() noexcept
    {
        if (m_state && m_state->Pending)
        {
            m_state->Active = std::move(m_state->Pending);
            m_state->FailedStartup.clear();
        }
    }

    void NativeGamePlay::Stop() noexcept
    {
        if (m_state && m_state->Active)
        {
            m_state->Active->Stop();
        }
        if (m_state && m_state->Pending)
        {
            m_state->Pending->Stop();
        }
    }
}
#else
namespace libe
{
    struct NativeGamePlay::State
    {
    };

    bool NativeGamePlay::Start(Scene&)
    {
        return false;
    }

    void NativeGamePlay::Commit() noexcept
    {
    }

    void NativeGamePlay::Stop() noexcept
    {
    }
}
#endif

libe::NativeGamePlay::NativeGamePlay() = default;
libe::NativeGamePlay::~NativeGamePlay() = default;
