#include "Engine.h"
#include "Launch.h"
#include "PlatformDefines.h"
#include "Protocol.h"
#include "StaticMeshComponent.h"
#include "WeakPtr.h"
#include <cstdio>
#include <cstdlib>

namespace probe
{
    using namespace libe;

    class Simulation final : public Actor
    {
    public:
        explicit Simulation(Engine& engine) : m_engine(engine)
        {
            SetTickEnabled(true);
        }

        virtual void BeginPlay() override
        {
            Require(!GetGameViewport() && m_id == NetworkId::Invalid, "Expected a single headless BeginPlay.");
            const auto actor = GetScene()->FindActorByName(ScriptText{.Value = String(u"Probe")});
            Require(actor != nullptr, "Missing startup scene actor.");
            const auto component = actor->GetComponent<StaticMeshComponent>();
            Require(component && component->GetMesh() && !component->GetMesh()->GetIndices().empty() &&
                !component->GetMaterial(), "Expected server mesh geometry without a material.");
            m_subject = actor;
            m_id = m_objects.RegisterReplicated(actor.AsRef(), 1);
            Check(m_objects.SetState(m_id, m_revision));
            std::printf("begin %u\n", static_cast<unsigned>(m_server.GetLocalEndpoint().Port));
            std::fflush(stdout);
        }

        virtual void Tick(float deltaTime) override
        {
            Require(deltaTime > 0 && !m_engine.IsExitRequested(), "Invalid server tick.");
            ++m_ticks;
            Check(m_server.Tick());
            DrainEvents();

            if (m_ownerReady && m_observerReady)
            {
                if (m_revision.Value == 1 && !m_reconnected)
                {
                    // Keep the observer connected while the owner rebuilds its view on the same socket.
                    Check(m_server.Disconnect(m_owner));
                    DrainEvents();
                }
                else if (m_revision.Value == 2)
                {
                    if (!m_waitingForSignal)
                    {
                        m_engine.RequestExit();
                    }
                    else if (!m_announced)
                    {
                        std::puts("stop");
                        std::fflush(stdout);
                        m_announced = true;
                    }
                    return;
                }
                else
                {
                    ++m_revision.Value;
                    Check(m_objects.SetState(m_id, m_revision));
                    m_ownerReady = m_observerReady = false;
                }
            }

            const auto actor = m_subject.Lock();
            Require(actor != nullptr, "Startup actor disappeared.");
            auto& pose = actor->GetTransform();
            pose.Position[0] += deltaTime;
            pose.Position[1] = static_cast<float>(m_revision.Value);
            m_elapsed += std::chrono::duration<double>(deltaTime);
            const NetworkTransform frame{.Id = m_id, .Value = pose};
            Check(m_objects.Flush(m_server));
            Check(m_objects.SendTransforms(m_server, std::chrono::duration_cast<std::chrono::milliseconds>(m_elapsed),
                std::span(&frame, 1)));
        }

        virtual void EndPlay() override
        {
            Require(m_engine.IsExitRequested() != m_waitingForSignal && m_reconnected &&
                m_revision.Value == 2 && m_ownerReady && m_observerReady, "Premature server shutdown.");
            Check(m_server.Disconnect(m_owner));
            Check(m_server.Disconnect(m_observer));
            DrainEvents();
            Require(!m_owner && !m_observer && m_objects.Unregister(m_id), "Incomplete server cleanup.");
            std::printf("end %u\n", m_ticks);
        }

    private:
        void Join(const UdpEvent& event)
        {
            Require(m_objects.AddConnection(event.Id), "Duplicate connection.");
            if (!m_owner)
            {
                if (m_previousOwner)
                {
                    Require(event.Id != m_previousOwner && event.Peer == m_ownerEndpoint && m_observer,
                        "Expected a fresh owner session on the original port.");
                    m_reconnected = true;
                }
                m_ownerEndpoint = event.Peer;
                m_owner = event.Id;
                Require(m_objects.SetOwner(m_id, m_owner), "Failed to assign authority.");
            }
            else
            {
                Require(!m_observer && event.Peer != m_ownerEndpoint, "Expected an independent observer.");
                m_observer = event.Id;
            }
        }

        void Leave(const UdpEvent& event)
        {
            Require(event.Reason == UdpDisconnectReason::Local && m_objects.RemoveConnection(event.Id) &&
                !m_objects.GetStats(event.Id) && !m_server.GetStats(event.Id), "Unexpected session shutdown.");
            if (event.Id == m_owner)
            {
                Require(!m_objects.GetOwner(m_id) && m_objects.Resolve(m_id), "Owner survived disconnect or actor vanished.");
                m_previousOwner = m_owner;
                m_owner = 0;
                m_ownerReady = false;
            }
            else
            {
                Require(event.Id == m_observer, "Unknown departing observer.");
                m_observer = 0;
            }
        }

        void DrainEvents()
        {
            while (const auto event = m_server.PollEvent())
            {
                switch (event->Type)
                {
                case UdpEventType::ConnectionRequested:
                    Check(m_server.Accept(event->Id));
                    break;
                case UdpEventType::Connected:
                    Join(*event);
                    break;
                case UdpEventType::ReliableData:
                    Require(Reports::Dispatch(*event, [&](UdpConnectionId sender, Observed report)
                    {
                        const bool owner = sender == m_owner;
                        auto& ready = owner ? m_ownerReady : m_observerReady;
                        Require((owner || sender == m_observer) && !ready && report.Id == m_id &&
                            report.Value == m_revision.Value && static_cast<bool>(m_objects.ResolveOwned(m_id, sender)) == owner,
                            "Invalid observation or stale authority.");
                        ready = true;
                    }), "Invalid client message.");
                    break;
                case UdpEventType::Disconnected:
                    Leave(*event);
                    break;
                default:
                    throw std::runtime_error("Unexpected server event.");
                }
            }
        }

#if PLATFORM_LINUX
        const bool m_waitingForSignal = std::getenv("LIBE_PROBE_SIGTERM") != nullptr;
#else
        const bool m_waitingForSignal = false;
#endif
        bool m_announced = false;
        Engine& m_engine;
        UdpServer m_server{Ipv4Endpoint::Loopback(0), 2};
        ServerNetworkObjects m_objects;
        WeakPtr<Actor> m_subject = nullptr;
        NetworkId m_id = NetworkId::Invalid;
        Revision m_revision;
        UdpConnectionId m_owner = 0;
        UdpConnectionId m_previousOwner = 0;
        UdpConnectionId m_observer = 0;
        Ipv4Endpoint m_ownerEndpoint{};
        bool m_ownerReady = false;
        bool m_observerReady = false;
        bool m_reconnected = false;
        uint32_t m_ticks = 0;
        std::chrono::duration<double> m_elapsed{};
    };
}

namespace libe
{
    ApplicationDesc GetApplicationDesc()
    {
        return ApplicationDesc
        {
            .Window = {},
            .Configure = [](Engine& engine)
            {
                engine.GetScene()->CreateActor<probe::Simulation>(engine);
            },
        };
    }
}
