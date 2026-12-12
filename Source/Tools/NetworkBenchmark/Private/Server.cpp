#include "Benchmark.h"
#include "Engine.h"
#include "NetworkObjects.h"
#include "PlatformDefines.h"
#include "PlatformProcess.h"
#include <fmt/format.h>
#include <algorithm>
#include <cstdio>
#include <numeric>
#include <unordered_map>

#if PLATFORM_WINDOWS
#pragma push_macro("TEXT")
#undef TEXT
#include <windows.h>
#include <psapi.h>
#pragma pop_macro("TEXT")
#elif PLATFORM_LINUX
#include <filesystem>
#include <limits>
#include <string>
#include <unistd.h>
#else
#include <sys/resource.h>
#endif

namespace benchmark
{
    using namespace libe;
    using namespace std::chrono_literals;

    namespace
    {
        constexpr size_t kWarmupTicks = 30;
        constexpr size_t kInputCheckTicks = 150;

        double PeakResidentMiB()
        {
#if PLATFORM_WINDOWS
            PROCESS_MEMORY_COUNTERS counters{};
            if (!GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
            {
                throw std::runtime_error("Cannot read server working set.");
            }
            return static_cast<double>(counters.PeakWorkingSetSize) / (1024 * 1024);
#elif PLATFORM_LINUX
            // ru_maxrss can include the Python launcher's resident set before exec.
            // VmHWM belongs to the current executable's address space.
            std::ifstream status("/proc/self/status");
            std::string key;
            while (status >> key)
            {
                uint64_t kib;
                if (key == "VmHWM:" && status >> kib)
                {
                    return static_cast<double>(kib) / 1024;
                }
                status.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
            }
            throw std::runtime_error("Cannot read VmHWM from /proc/self/status.");
#else
            rusage usage{};
            if (getrusage(RUSAGE_SELF, &usage) != 0)
            {
                throw std::runtime_error("Cannot read peak resident memory.");
            }
            return static_cast<double>(usage.ru_maxrss) / (PLATFORM_MACOS ? 1024 * 1024 : 1024);
#endif
        }

        class MovingActor final : public Actor
        {
        public:
            virtual void Tick(float deltaTime) override
            {
                GetTransform().Position[0] += deltaTime;
            }
        };

        struct Server
        {
            Engine Simulation;
            UdpServer Session;
            ServerNetworkObjects Objects;
            std::vector<SharedRef<MovingActor>> Actors;
            std::vector<NetworkTransform> Frame;
            std::unordered_map<UdpConnectionId, size_t> Inputs;

            explicit Server(Load load)
                : Session(Ipv4Endpoint::Loopback(0), load.Clients)
            {
                const auto scene = Simulation.GetScene();
                for (size_t index = 0; index < load.Actors; ++index)
                {
                    const auto actor = scene->CreateActor<MovingActor>();
                    actor->SetTickEnabled(true);
                    actor->GetTransform().Position[2] = static_cast<float>(index);
                    const auto id = Objects.RegisterReplicated(actor, 1);
                    if (id == NetworkId::Invalid)
                    {
                        throw std::runtime_error("Failed to register actor.");
                    }
                    Actors.push_back(actor);
                    Frame.push_back(NetworkTransform{.Id = id});
                }
                scene->BeginPlay();
            }

            ~Server()
            {
                Simulation.GetScene()->EndPlay();
            }

            void Receive(Clock::time_point now)
            {
                Check(Session.Tick(now));
                while (const auto event = Session.PollEvent())
                {
                    switch (event->Type)
                    {
                    case UdpEventType::ConnectionRequested:
                        Check(Session.Accept(event->Id));
                        break;
                    case UdpEventType::Connected:
                        if (!Objects.AddConnection(event->Id))
                        {
                            throw std::runtime_error("Failed to register peer.");
                        }
                        Inputs.emplace(event->Id, 0);
                        break;
                    case UdpEventType::Data:
                        if (event->Payload.size() != sizeof(Input))
                        {
                            throw std::runtime_error("Unexpected input size.");
                        }
                        ++Inputs.at(event->Id);
                        break;
                    default:
                        throw std::runtime_error("Unexpected server event or lost client.");
                    }
                }
            }

            void Join(Load load, size_t budget)
            {
                const auto deadline = Clock::now() + 60s;
                while (Clock::now() < deadline)
                {
                    const auto now = Clock::now();
                    Receive(now);
                    const auto error = Objects.Flush(Session);
                    if (error != std::errc::operation_would_block)
                    {
                        Check(error);
                    }
                    if (!error && Inputs.size() == load.Clients && std::ranges::all_of(Inputs, [&](const auto& peer)
                    {
                        return peer.second != 0 && Session.GetStats(peer.first)->ReliableWindowUsed == 0;
                    }))
                    {
                        for (const auto& peer : Inputs)
                        {
                            if (budget < load.Actors && !Objects.SetTransformBudget(peer.first, budget))
                            {
                                throw std::runtime_error("Could not apply transform budget.");
                            }
                        }
                        return;
                    }
                    PlatformProcess::SleepUntil(now + kInterval);
                }
                throw std::runtime_error("Initial replication did not finish within 60 seconds.");
            }

            void Tick(Clock::time_point now, Clock::duration delta, std::chrono::milliseconds time, bool quantized)
            {
                Receive(now);
                Simulation.Tick(std::chrono::duration<float>(delta).count());
                for (size_t index = 0; index < Actors.size(); ++index)
                {
                    Frame[index].Value = Actors[index]->GetTransform();
                }
                Check(Objects.Flush(Session));
                Check(quantized ? Objects.SendTransforms(Session, time, Frame, TransformQuantization{})
                                : Objects.SendTransforms(Session, time, Frame));
            }
        };
    }

    Resources SampleResources()
    {
#if PLATFORM_WINDOWS
        PROCESS_MEMORY_COUNTERS memory{};
        DWORD handles;
        if (!GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory)) ||
            !GetProcessHandleCount(GetCurrentProcess(), &handles))
        {
            throw std::runtime_error("Cannot sample process resources.");
        }
        return Resources{.ResidentBytes = memory.WorkingSetSize, .Handles = handles};
#elif PLATFORM_LINUX
        std::ifstream memory("/proc/self/statm");
        uint64_t total;
        uint64_t resident;
        const auto pageSize = sysconf(_SC_PAGESIZE);
        if (!(memory >> total >> resident) || pageSize <= 0)
        {
            throw std::runtime_error("Cannot read process resident size.");
        }
        memory.close();
        // Exclude the directory descriptor opened by the iterator itself.
        const auto descriptors = std::ranges::distance(std::filesystem::directory_iterator("/proc/self/fd"));
        return Resources{.ResidentBytes = resident * pageSize, .Handles = static_cast<size_t>(descriptors - 1)};
#else
        throw std::runtime_error("Resource sampling requires Windows or Linux.");
#endif
    }

    ResourceLog::ResourceLog(const char* path)
    {
        if (path)
        {
            m_output.exceptions(std::ios::failbit | std::ios::badbit);
            m_output.open(path, std::ios::out | std::ios::noreplace);
            m_output << "elapsed_s,resident_bytes,handles\n";
        }
    }

    void ResourceLog::Sample(Clock::time_point now, bool final)
    {
        if (!m_output.is_open() || (!final && now < m_next))
        {
            return;
        }
        const auto resources = SampleResources();
        m_output << fmt::format("{:.3f},{},{}\n", std::chrono::duration<double>(now - m_start).count(),
            resources.ResidentBytes, resources.Handles);
        m_output.flush();
        m_next = now + 5s;
    }

    void RunServer(Load load, size_t ticks, size_t budget, bool quantized, const char* log)
    {
        Server server(load);
        ResourceLog resources(log);
        fmt::print("{}\n", server.Session.GetLocalEndpoint().Port);
        std::fflush(stdout);
        const auto start = Clock::now();
        server.Join(load, budget);
        const auto joined = Clock::now();

        // Touch the complete timing buffer before sampling so it cannot mimic steady memory growth.
        std::vector<double> workMs(ticks);
        using Milliseconds = std::chrono::duration<double, std::milli>;
        Clock::duration waiting{};
        Clock::duration late{};
        UdpTrafficStats baseline;
        auto previous = joined;
        PlatformProcess::SleepUntil(joined + kInterval);
        auto now = Clock::now();
        Clock::time_point begin;
        for (size_t index = 0; index < kWarmupTicks + ticks; ++index)
        {
            if (index == kWarmupTicks)
            {
                for (auto& peer : server.Inputs)
                {
                    peer.second = 0;
                }
                baseline = server.Session.GetTraffic();
                begin = now;
            }

            // Match ServerLoop's cap, including its lack of catch-up after a late wake.
            const auto deadline = now + kInterval;
            server.Tick(now, now - previous, std::chrono::duration_cast<std::chrono::milliseconds>(now - start), quantized);
            const auto measured = index < kWarmupTicks ? 0 : index - kWarmupTicks + 1;
            // Keep at least one full input window for the final workload check.
            if (log && measured && measured % kInputCheckTicks == 0 && ticks - measured >= kInputCheckTicks)
            {
                for (auto& [connection, inputs] : server.Inputs)
                {
                    if (!inputs)
                    {
                        throw std::runtime_error("Client input stalled during the soak run.");
                    }
                    inputs = 0;
                }
            }
            resources.Sample(now, measured == ticks);
            const auto done = Clock::now();
            previous = now;
            PlatformProcess::SleepUntil(deadline);
            now = Clock::now();
            if (index >= kWarmupTicks)
            {
                workMs[index - kWarmupTicks] = Milliseconds(done - previous).count();
                waiting += now - done;
                if (done < deadline && now > deadline)
                {
                    late += now - deadline;
                }
            }
        }
        const double elapsed = std::chrono::duration<double>(now - begin).count();
        const auto totals = server.Session.GetTraffic();
        const double peakMiB = PeakResidentMiB();

        uint64_t batches = 0;
        for (const auto& [connection, inputs] : server.Inputs)
        {
            const auto stats = server.Objects.GetStats(connection).value();
            if (inputs == 0 || stats.TransformsSent != budget * (ticks + kWarmupTicks) ||
                stats.QuantizedTransforms != (quantized ? stats.TransformsSent : 0))
            {
                throw std::runtime_error("Missing input or incomplete transform workload.");
            }
            batches += stats.TransformBatchesSent.Messages;
            Check(server.Session.Disconnect(connection));
            if (!server.Objects.RemoveConnection(connection) || server.Session.GetStats(connection) ||
                server.Objects.GetStats(connection))
            {
                throw std::runtime_error("Server retained state after disconnect.");
            }
        }

        std::ranges::sort(workMs);
        const double mean = std::accumulate(workMs.begin(), workMs.end(), 0.0) / ticks;
        const auto overruns = std::ranges::count_if(workMs, [](double value)
        {
            return value > Milliseconds(kInterval).count();
        });
        fmt::print("join_s,elapsed_s,hz,mean_ms,p95_ms,max_ms,overruns,wait_ms,wake_late_ms,peak_mib,tx_bytes_tick,tx_bytes_s,rx_bytes_s,"
            "tx_packets_s,rx_packets_s,batches_sent_incl_warmup\n"
            "{:.3f},{:.3f},{:.2f},{:.4f},{:.4f},{:.4f},{},{:.4f},{:.4f},{:.2f},{:.1f},{:.0f},{:.0f},{:.1f},{:.1f},{}\n",
            std::chrono::duration<double>(joined - start).count(), elapsed, ticks / elapsed,
            mean, workMs[(ticks * 95 - 1) / 100], workMs.back(), overruns,
            Milliseconds(waiting).count() / ticks, Milliseconds(late).count() / ticks, peakMiB,
            static_cast<double>(totals.SentBytes - baseline.SentBytes) / ticks,
            (totals.SentBytes - baseline.SentBytes) / elapsed, (totals.ReceivedBytes - baseline.ReceivedBytes) / elapsed,
            (totals.SentPackets - baseline.SentPackets) / elapsed, (totals.ReceivedPackets - baseline.ReceivedPackets) / elapsed,
            batches);

        // Keep the port bound until the driver has consumed every close. Otherwise
        // a final input or heartbeat can trigger an ICMP error on Windows.
        std::getchar();
    }
}
