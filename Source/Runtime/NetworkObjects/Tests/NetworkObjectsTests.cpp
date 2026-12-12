#include "ClientPrediction.h"
#include "NetworkObjects.h"
#include "WeakPtr.h"
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <thread>

namespace
{
    using namespace libe;

    class Target final : public Object
    {
    };

    struct Position
    {
        static constexpr uint16_t kFieldId = 1;
        float X = 0;

        void Serialize(Archive& archive)
        {
            archive << X;
        }
    };

    struct Visibility
    {
        static constexpr uint16_t kFieldId = 2;
        bool Visible = false;

        void Serialize(Archive& archive)
        {
            archive << Visible;
        }
    };

    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    void TestPrediction()
    {
        // Appending digits makes both replay order and the choice of starting state observable.
        ClientPrediction<int, int> prediction(0, 3);
        int steps = 0;
        auto simulate = [&](int state, int digit)
        {
            ++steps;
            return state * 10 + digit;
        };
        Require(prediction.Predict(1, simulate) == 1 && prediction.Predict(2, simulate) == 2 &&
            prediction.Predict(3, simulate) == 3 && !prediction.Predict(4, simulate) &&
            prediction.Current() == 123 && steps == 3, "Full history advanced prediction.");

        Require(prediction.Reconcile(0, 1, 4, simulate) && prediction.Current() == 423 && steps == 5,
            "Correction did not replay exactly the unprocessed inputs.");
        const auto pending = prediction.Pending();
        Require(pending.size() == 2 && pending.front().Sequence == 2 && pending.front().Value == 2 &&
            pending.back().Sequence == 3 && pending.back().Value == 3, "Lost pending input identity.");
        Require(prediction.Predict(4, simulate) == 4 && prediction.Reconcile(2, 1, 5, simulate) &&
            prediction.Current() == 5234 && steps == 9, "A new tick with the same acknowledgment was ignored.");

        Require(!prediction.Reconcile(1, 2, 0, simulate) && !prediction.Reconcile(2, 2, 0, simulate) &&
            !prediction.Reconcile(3, 0, 0, simulate) && !prediction.Reconcile(3, 5, 0, simulate) &&
            prediction.Current() == 5234 && prediction.Pending().size() == 3 && steps == 9,
            "Stale or impossible correction changed prediction.");
        Require(prediction.Reconcile(3, 4, 6, simulate) && prediction.Current() == 6 &&
            prediction.Pending().empty() && steps == 9 && prediction.Predict(7, simulate) == 5 &&
            prediction.Current() == 67, "Full acknowledgment broke input sequencing.");
    }

    void TestAuthority()
    {
        ServerNetworkObjects server;
        const auto first = MakeShared<Target>();
        const auto second = MakeShared<Target>();
        const auto third = MakeShared<Target>();
        Require(!server.AddConnection(0) && server.Register(first, 1) == NetworkId::Invalid,
            "Accepted an unknown owner.");
        Require(server.AddConnection(1) && server.AddConnection(2) && !server.AddConnection(1),
            "Unexpected connection registration.");

        const auto id = server.Register(first, 1);
        const auto other = server.Register(second, 2);
        const auto unowned = server.Register(third);
        Require(id != NetworkId::Invalid && server.FindId(first) == id && server.Resolve(id) == first,
            "Broken server identity.");
        Require(server.Register(first, 2) == NetworkId::Invalid && !server.SetOwner(id, 3) &&
            server.ResolveOwned(id, 1) == first && !server.ResolveOwned(id, 2), "Owner changed without approval.");
        Require(!server.ResolveOwned(unowned, 0) && !server.ResolveOwned(unowned, 1),
            "An unowned object accepted client input.");
        Require(server.SetOwner(id, 2) && !server.ResolveOwned(id, 1) && server.ResolveOwned(id, 2) == first,
            "Owner transfer failed.");
        Require(server.SetOwner(unowned, 1) && server.RemoveConnection(2) && !server.RemoveConnection(2) &&
            server.GetOwner(id) == 0 && server.GetOwner(other) == 0 && server.Resolve(id) == first &&
            server.ResolveOwned(unowned, 1) == third, "Disconnect revoked the wrong objects.");
        Require(server.AddConnection(2) && !server.ResolveOwned(id, 2) && !server.ResolveOwned(other, 2),
            "Connection reuse restored old ownership.");

        Require(server.Unregister(id) && !server.Resolve(id) && server.FindId(first) == NetworkId::Invalid,
            "Unregistration left a mapping.");
        const auto replacement = server.Register(first, 1);
        Require(replacement != NetworkId::Invalid && replacement != id && !server.ResolveOwned(id, 1),
            "A stale ID addressed a later registration.");
        auto retained = server.Resolve(replacement);
        first.Destroy();
        Require(!retained && !server.ResolveOwned(replacement, 1) && !server.SetOwner(replacement, 2) &&
            server.GetOwner(replacement) == 0 && server.FindId(first) == NetworkId::Invalid &&
            server.Register(first) == NetworkId::Invalid && server.PruneExpired() == 1,
            "Logical destruction left an authorized object.");
    }

    UdpEvent TakeData(auto& session, std::chrono::steady_clock::time_point now)
    {
        using Clock = std::chrono::steady_clock;
        const auto deadline = Clock::now() + std::chrono::seconds(3);
        while (Clock::now() < deadline)
        {
            Require(!session.Tick(now), "Session tick failed.");
            if (auto event = session.PollEvent())
            {
                Require(event->Type == UdpEventType::Data, "Expected an unordered packet.");
                return std::move(*event);
            }
            std::this_thread::yield();
        }
        throw std::runtime_error("Missing session data.");
    }

    UdpEvent TestTransforms(UdpServer& server, UdpClient& client, ServerNetworkObjects& objects,
        ClientNetworkObjects& replicas, NetworkId id, NetworkId other, auto&& handle)
    {
        using namespace std::chrono_literals;
        using Clock = std::chrono::steady_clock;
        using Result = NetworkObjectResult;
        std::array frame = {NetworkTransform{.Id = other}, NetworkTransform{.Id = id}};
        auto& moving = frame.back();
        auto capture = [&](std::chrono::milliseconds time)
        {
            Require(!objects.SendTransforms(server, time, frame), "Transform send failed.");
            return TakeData(client, Clock::time_point{});
        };

        moving.Value.Position[0] = std::numeric_limits<float>::infinity();
        Require(objects.SendTransforms(server, 0ms, frame) == std::errc::invalid_argument,
            "Accepted non-finite movement.");
        moving.Value.Position[0] = 0;
        const auto initial = capture(0ms);
        Require(!replicas.LatestTransformTime() && !replicas.SampleTransform(id, 0ms) &&
            handle(initial) == Result::Applied && replicas.SampleTransform(other, 0ms) &&
            objects.SendTransforms(server, 0ms, frame) == std::errc::invalid_argument,
            "Incorrect initial transform batch or timestamp.");

        moving.Value.Position[0] = 50;
        const auto delayed = capture(50ms);
        moving.Value.Position[0] = 10;
        moving.Value.Scale = Vector3f(3);
        moving.Value.Rotation = Quaternionf(0, -3, 0, -4);
        const auto next = capture(100ms);
        auto bad = next;
        bad.Payload.pop_back();
        Require(handle(bad) == Result::Rejected, "Accepted incomplete transform data.");
        bad = next;
        // Zero the second record's quaternion. Even the first record must remain unapplied.
        std::fill(bad.Payload.end() - 7 * sizeof(float), bad.Payload.end() - 3 * sizeof(float), std::byte{});
        Require(handle(bad) == Result::Rejected && replicas.LatestTransformTime() == 0ms &&
            replicas.SampleTransform(id, 100ms).value().Position[0] == 0, "Partially applied a corrupt batch.");
        Require(handle(next) == Result::Applied && handle(delayed) == Result::Applied &&
            handle(initial) == Result::Applied && replicas.LatestTransformTime() == 100ms,
            "Reordered traffic changed the playback clock.");
        const auto middle = replicas.SampleTransform(id, 50ms);
        Require(middle && middle->Position[0] == 5 && middle->Scale == Vector3f(2) &&
            std::abs(middle->Rotation.Vector_[1] - 0.31622777f) < 0.00001f &&
            replicas.SampleTransform(id, -1ms).value().Position[0] == 0 &&
            replicas.SampleTransform(id, 1s).value().Position[0] == 10, "Incorrect interpolation across a gap.");

        ++moving.Continuity;
        moving.Value.Position[0] = 1000;
        const auto teleport = capture(200ms);
        Require(handle(teleport) == Result::Applied && replicas.SampleTransform(id, 199ms).value().Position[0] == 10 &&
            replicas.SampleTransform(id, 200ms).value().Position[0] == 1000, "Interpolated through a teleport.");
        return teleport;
    }

    void TestQuantization(UdpServer& server, UdpClient& client, ServerNetworkObjects& objects,
        ClientNetworkObjects& replicas, NetworkId id, NetworkId other, auto&& handle,
        std::chrono::steady_clock::time_point now)
    {
        using namespace std::chrono_literals;
        using Result = NetworkObjectResult;
        const TransformQuantization steps
        {
            .PositionStep = 0.25f,
            .ScaleStep = 0.125f,
        };
        std::array frame = {NetworkTransform{.Id = other}, NetworkTransform{.Id = id}};
        auto& pose = frame.back().Value;
        pose.Position = Vector3f(-1.4f, 100, 2.6f);
        pose.Scale = Vector3f(-1.2f, 0, 1);
        pose.Rotation = Quaternionf(1, -4, 2, 3);
        ++frame.back().Continuity;
        Require(objects.SendTransforms(server, 1100ms, frame, TransformQuantization{.ScaleStep = 0}) ==
            std::errc::invalid_argument && !objects.SendTransforms(server, 1100ms, frame, steps),
            "Invalid steps consumed the frame.");
        const auto packet = TakeData(client, now);
        Require(packet.Payload.size() == 19 + 2 * 44, "Unexpected compressed batch size.");
        auto bad = packet;
        // Set the reserved high bit in the last quaternion. Neither record may be applied.
        bad.Payload[bad.Payload.size() - 7] |= std::byte{0x80};
        Require(handle(bad) == Result::Rejected && replicas.LatestTransformTime() == 1s &&
            handle(packet) == Result::Applied, "Invalid packed rotation changed the replica history.");
        const auto sample = replicas.SampleTransform(id, 1100ms).value();
        const Vector3f axis(1, 0, 0);
        Require(sample.Position == Vector3f(-1.5f, 100, 2.5f) && sample.Scale == Vector3f(-1.25f, 0, 1) &&
            (sample.Rotation.RotateVector(axis) - pose.Rotation.RotateVector(axis)).Length() < 0.0002f &&
            replicas.SampleTransform(id, 1099ms).value().Position[0] == 0,
            "Quantization changed the rotation, continuity or rounding rule.");

        pose.Scale[0] = 4096;
        Require(!objects.SendTransforms(server, 1200ms, std::span(frame).last(1), steps) &&
            handle(TakeData(client, now)) == Result::Applied &&
            replicas.SampleTransform(id, 1200ms).value().Position == pose.Position &&
            replicas.SampleTransform(id, 1200ms).value().Scale == pose.Scale,
            "Out-of-range scale did not preserve the full pose.");
    }

    void TestClock(UdpServer& server, UdpClient& client, ServerNetworkObjects& objects,
        ClientNetworkObjects& replicas, NetworkId id, auto&& handle, std::chrono::steady_clock::time_point& now)
    {
        using namespace std::chrono_literals;
        using Result = NetworkObjectResult;
        Require(!replicas.EstimatedServerTime(now) && !replicas.RenderTime(now) &&
            !replicas.SyncTime(client, now) && replicas.RenderTime(now) == 100ms,
            "Playback did not start from the buffered 200 ms frame.");
        const auto request = TakeData(server, now);
        auto bad = request;
        bad.Id = 0;
        Require(objects.HandleTimeRequest(server, bad, 200ms) == Result::Rejected &&
            objects.HandleTimeRequest(server, request, -1ms) == Result::Rejected, "Accepted invalid time request.");
        bad = request;
        bad.Payload.pop_back();
        Require(objects.HandleTimeRequest(server, bad, 200ms) == Result::Rejected, "Accepted partial probe.");
        bad.Payload.front() = std::byte{};
        Require(objects.HandleTimeRequest(server, bad, 200ms) == Result::Ignored &&
            objects.HandleTimeRequest(server, request, 220ms) == Result::Applied, "Time probe dispatch failed.");

        now += 40ms;
        const auto reply = TakeData(client, now);
        bad = reply;
        bad.Payload.push_back(std::byte{});
        Require(handle(bad) == Result::Rejected && handle(reply) == Result::Applied &&
            !replicas.SyncTime(client, now) && replicas.EstimatedServerTime(now) == 240ms,
            "Expected half the round trip added to the server timestamp.");
        auto played = replicas.RenderTime(now).value();
        Require(played > 100ms && played < 150ms, "Playback jumped on the first reply.");

        const std::array frame = {NetworkTransform{.Id = id}};
        for (int i = 1; i <= 12; ++i)
        {
            const auto time = 200ms + i * 50ms;
            now += i % 2 == 1 ? 90ms : 10ms;
            Require(!objects.SendTransforms(server, time, frame) && handle(TakeData(client, now)) == Result::Applied &&
                !replicas.SyncTime(client, now), "Jittered frame failed.");
            const auto render = replicas.RenderTime(now).value();
            Require(render >= played && render <= time && replicas.RenderTime(now) == render,
                "Playback reversed, extrapolated or changed within a frame.");
            played = render;
        }
        Require(played < 700ms, "Jitter did not increase the playback delay.");

        now += 360ms;
        Require(!replicas.SyncTime(client, now) && replicas.RenderTime(now) == 800ms,
            "Playback advanced beyond the newest frame.");
        const auto lost = TakeData(server, now);
        Require(lost.Payload != request.Payload, "Repeated a sequence number.");
        now += 2s;
        Require(!replicas.SyncTime(client, now), "Lost probe stalled synchronization.");
        const auto retry = TakeData(server, now);
        Require(objects.HandleTimeRequest(server, retry, 3220ms) == Result::Applied, "Probe retry failed.");
        now += 20ms;
        Require(handle(reply) == Result::Applied && handle(TakeData(client, now)) == Result::Applied &&
            !replicas.SyncTime(client, now) && replicas.EstimatedServerTime(now) == 3230ms,
            "A delayed reply replaced a fresh measurement.");
    }

    void TestLifecycle()
    {
        using Result = NetworkObjectResult;
        using Event = UdpEventType;
        using Clock = std::chrono::steady_clock;
        constexpr auto local = Ipv4Endpoint::Loopback(0);
        UdpServer server(local, 1);
        UdpClient client(local);
        ServerNetworkObjects objects;
        ClientNetworkObjects replicas;
        const auto manual = MakeShared<Target>();
        Require(objects.RegisterReplicated(manual, 0) == NetworkId::Invalid &&
            objects.Register(manual) != NetworkId::Invalid, "Invalid replica type reserved an identity.");
        const auto selective = MakeShared<Target>();
        const auto selectiveId = objects.RegisterReplicated(selective, 42, 0, NetworkRelevancy::Explicit);
        Require(!objects.SetState(selectiveId, Visibility{true}) &&
            !objects.SetRelevant(selectiveId, 0, true), "Invalid explicit registration.");

        // A late join requires multiple windows. Mutate the world before the first window drains.
        constexpr size_t window = UdpSessionOptions::kReliableWindow;
        constexpr size_t batch = (UdpSessionOptions::kMaxReliablePayload - 12) / 11;
        constexpr size_t pending = window * batch;
        std::vector<SharedRef<Target>> originals;
        std::vector<NetworkId> ids;
        for (size_t i = 0; i < pending + 2; ++i)
        {
            originals.push_back(MakeShared<Target>());
            ids.push_back(objects.RegisterReplicated(originals.back(), 42));
            // Exercise multiple field windows without making every extra replica send a field.
            if (i < window || i >= pending)
            {
                Require(!objects.SetState(ids.back(), Visibility{true}), "Initial visibility failed.");
            }
        }

        Require(objects.SetState(objects.FindId(manual), Position{}) == std::errc::invalid_argument &&
            !objects.SetState(ids.front(), Position{1}),
            "Incorrect initial field registration.");

        std::map<NetworkId, SharedRef<Target>> copies;
        size_t created = 0;
        size_t removed = 0;
        auto create = [&](NetworkId id, uint16_t type) -> SharedPtr<Object>
        {
            Require(type == 42 && !copies.contains(id), "Invalid or repeated spawn.");
            ++created;
            return copies.emplace(id, MakeShared<Target>()).first->second;
        };
        auto destroy = [&](NetworkId id, const SharedRef<Object>& target)
        {
            Require(!replicas.Resolve(id) && copies.at(id) == target, "Replica still bound during removal.");
            copies.erase(id);
            ++removed;
        };
        std::vector<float> positions;
        std::map<NetworkId, bool> visible;
        auto apply = [&](NetworkId id, const SharedRef<Object>& target, const auto& value)
        {
            Require(copies.at(id) == target && replicas.Resolve(id) == target,
                "Field applied outside the replica lifetime.");
            if constexpr (std::same_as<std::remove_cvref_t<decltype(value)>, Position>)
            {
                Require(id == ids.front(), "Wrong position target.");
                positions.push_back(value.X);
            }
            else
            {
                Require(value.Visible && visible.emplace(id, value.Visible).second,
                    "Stale or redundant visibility field.");
            }
            return true;
        };
        auto handle = [&](const UdpEvent& event)
        {
            return replicas.Handle<Position, Visibility>(event, create, destroy, apply);
        };

        UdpConnectionId connection = 0;
        std::optional<UdpEvent> first;
        std::optional<UdpEvent> field;
        Clock::time_point now{};
        auto pump = [&](auto done)
        {
            const auto deadline = Clock::now() + std::chrono::seconds(3);
            while (!done())
            {
                Require(Clock::now() < deadline, "Timed out waiting for lifecycle changes.");
                Require(!server.Tick(now), "Server tick failed.");
                while (auto event = server.PollEvent())
                {
                    if (event->Type == Event::ConnectionRequested)
                    {
                        Require(!server.Accept(event->Id), "Failed to accept.");
                    }
                    else if (event->Type == Event::Connected)
                    {
                        connection = event->Id;
                        Require(objects.AddConnection(connection), "Duplicate connection.");
                        Require(!objects.SetRelevant(objects.FindId(manual), connection, true) &&
                            objects.SetOwner(selectiveId, connection) && objects.SetOwner(ids[2], connection),
                            "Invalid relevancy target or owner.");
                        Require(objects.Flush(server) == std::errc::operation_would_block, "Expected a full window.");
                        const auto queued = objects.GetStats(connection).value();
                        Require(queued.LifecycleQueued.Messages == window &&
                            queued.LifecycleQueued.Bytes == window * (12 + batch * 11) && !queued.FieldsQueued.Messages &&
                            !server.GetStats(connection).value().Traffic.SentPackets,
                            "Blocked creation counted as queued or queued data counted as sent.");
                        Require(!objects.SetState(ids.front(), Position{2}) &&
                            objects.SetOwner(ids.front(), connection) && objects.Unregister(ids[1]) &&
                            objects.Unregister(ids.back()), "Failed to change the pending snapshot.");
                    }
                    else
                    {
                        Require(event->Type == Event::Disconnected && objects.RemoveConnection(event->Id),
                            "Unexpected server event.");
                        Require(!objects.GetStats(event->Id), "Retained removed connection stats.");
                        connection = 0;
                    }
                }
                const auto error = objects.Flush(server);
                Require(!error || error == std::errc::operation_would_block, "Lifecycle flush failed.");
                Require(!client.Tick(now), "Client tick failed.");
                while (auto event = client.PollEvent())
                {
                    const auto before = positions.size();
                    Require(handle(*event) == Result::Applied, "Failed to apply a lifecycle event.");
                    if (positions.size() != before)
                    {
                        field = *event;
                    }
                    if (!first && event->Type == Event::ReliableData)
                    {
                        first = *event;
                    }
                }
                std::this_thread::yield();
            }
        };
        Require(!client.Connect(server.GetLocalEndpoint()), "Connect failed.");
        pump([&]
        {
            return copies.contains(ids[pending]) && field && visible.size() == window;
        });
        Require(positions == std::vector<float>{2} && !visible.contains(ids[1]) && !visible.contains(ids.back()),
            "Stale initial field reached late joiner.");
        auto invalid = *field;
        invalid.Payload.pop_back();
        Require(handle(invalid) == Result::Rejected, "Accepted a truncated field.");
        invalid = *field;
        invalid.Payload.push_back(std::byte{});
        Require(handle(invalid) == Result::Rejected &&
            replicas.Handle<Visibility>(*field, create, destroy, apply) == Result::Rejected &&
            replicas.Handle(*field, create, destroy) == Result::Rejected && positions.size() == 1,
            "Invalid or unlisted field reached the callback.");

        Require(!objects.SetState(ids.front(), Position{3}) && !objects.SetState(ids.front(), Position{4}) &&
            !objects.SetState(ids.front(), Visibility{false}) && !objects.SetState(ids.front(), Visibility{true}),
            "Could not update fields.");
        pump([&]
        {
            return positions.size() >= 2;
        });
        Require(!objects.SetState(ids.front(), Position{4}) && !objects.Flush(server),
            "Repeated field write failed.");
        Require(created == pending + 1 && removed == 1 && replicas.IsLocalOwner(ids.front()) &&
            replicas.IsLocalOwner(ids[2]) && !replicas.IsLocalOwner(ids[3]) &&
            !copies.contains(ids[1]) && !copies.contains(ids.back()), "Late join diverged from server.");
        const auto joinedStats = objects.GetStats(connection).value();
        // Full batches, one remaining single create, one removal and one ownership update.
        Require(joinedStats.LifecycleQueued.Messages == window + 3 &&
            joinedStats.FieldsQueued.Messages == visible.size() + positions.size() &&
            joinedStats.LifecycleQueued.Bytes + joinedStats.FieldsQueued.Bytes +
                (joinedStats.LifecycleQueued.Messages + joinedStats.FieldsQueued.Messages) * 32 ==
                server.GetStats(connection).value().Traffic.SentBytes,
            "Reliable payload totals included blocked, coalesced or unchanged updates.");

        Require(first && handle(*first) == Result::Rejected && created == pending + 1, "Replayed a spawn.");
        ClientNetworkObjects limited(batch);
        const UdpEvent joined
        {
            .Type = Event::Connected,
            .Id = connection,
            .Peer = first->Peer,
        };
        Require(limited.Handle(joined, create, destroy) == Result::Applied, "Missing connection.");
        auto malformed = *first;
        malformed.Payload.pop_back();
        Require(limited.Handle(malformed, create, destroy) == Result::Rejected, "Accepted a truncated batch.");
        malformed = *first;
        // A bad type in the last record must not invoke even the first factory.
        malformed.Payload[malformed.Payload.size() - 3] = std::byte{};
        malformed.Payload[malformed.Payload.size() - 2] = std::byte{};
        Require(limited.Handle(malformed, create, destroy) == Result::Rejected, "Partially applied a corrupt batch.");
        malformed.Payload.front() = std::byte{};
        Require(handle(malformed) == Result::Ignored, "Consumed application traffic.");

        std::vector<SharedRef<Target>> staged;
        size_t attempts = 0;
        auto failThird = [&](NetworkId id, uint16_t) -> SharedPtr<Object>
        {
            Require(id == ids[attempts], "Changed creation order.");
            if (++attempts == 3)
            {
                return MakeShared<Target>();
            }
            return staged.emplace_back(MakeShared<Target>());
        };
        auto rollback = [&](NetworkId id, const SharedRef<Object>& target)
        {
            Require(!staged.empty() && staged.back() == target && !limited.Resolve(id), "Incorrect creation rollback.");
            staged.pop_back();
        };
        Require(limited.Handle(*first, failThird, rollback) == Result::Rejected &&
            attempts == 3 && staged.empty() && !limited.Resolve(ids.front()), "Kept a partially created batch.");
        Require(limited.Bind(ids.back(), manual, false) &&
            limited.Handle(*first, create, destroy) == Result::Rejected, "Exceeded the client binding limit.");

        const auto movement = TestTransforms(server, client, objects, replicas, ids.front(), ids[batch], handle);
        TestClock(server, client, objects, replicas, ids.front(), handle, now);

        // Prioritize the higher ID. A hidden object must never spend the only slot.
        const auto low = ids[2];
        const auto high = ids[3];
        Require(objects.SetTransformBudget(connection, 1) && objects.SetTransformPriority(high, connection, 2) &&
            !objects.SetTransformPriority(high, connection, 0) && objects.SetTransformPriority(selectiveId, connection, 9),
            "Invalid transform scheduling policy.");
        std::array updates =
        {
            NetworkTransform{.Id = high},
            NetworkTransform{.Id = selectiveId},
            NetworkTransform{.Id = low},
        };
        auto sendUpdate = [&](int i)
        {
            const auto time = std::chrono::milliseconds(800 + i);
            updates.front().Value.Position[0] = static_cast<float>(i);
            updates.back().Value.Position[0] = static_cast<float>(i);
            Require(!objects.SendTransforms(server, time, updates) && handle(TakeData(client, now)) == Result::Applied,
                "Budgeted transform failed.");
        };
        const auto latest = std::chrono::seconds(1);
        const auto beforeBudget = objects.GetStats(connection).value();
        sendUpdate(1);
        sendUpdate(2);
        Require(!replicas.SampleTransform(low, latest) && replicas.SampleTransform(high, latest).value().Position[0] == 2,
            "Exceeded the budget or ignored the weight.");
        sendUpdate(3);
        Require(replicas.SampleTransform(low, latest).value().Position[0] == 3 &&
            replicas.SampleTransform(high, latest).value().Position[0] == 2,
            "Starved the lower priority or sent a stale sample.");

        // A final pose survives a paused stream and re-entry, without competing for movement slots.
        using namespace std::chrono_literals;
        auto stopped = updates.front();
        stopped.Value.Position[0] = 40;
        Require(!objects.SleepTransform(803ms, stopped) && objects.SleepTransform(804ms, stopped) &&
            objects.IsTransformDormant(high) && !objects.SleepTransform(805ms, stopped),
            "Accepted an old or repeated sleep transition.");
        Require(objects.SetTransformBudget(connection, 0) &&
            !objects.SendTransforms(server, 804ms, updates), "Failed to pause movement.");
        pump([&]
        {
            return replicas.LatestTransformTime() == 804ms;
        });
        Require(replicas.SampleTransform(high, latest).value().Position[0] == 40 &&
            replicas.SampleTransform(low, latest).value().Position[0] == 3 &&
            objects.SetTransformBudget(connection, 1), "Paused stream lost the final pose or sent ordinary data.");
        sendUpdate(5);
        const auto budget = objects.GetStats(connection).value();
        Require(budget.SkippedOutsideView - beforeBudget.SkippedOutsideView == 4 &&
            budget.SkippedOverBudget - beforeBudget.SkippedOverBudget == 3 &&
            budget.SkippedDormant == 2 && budget.SkippedPaused == 2 &&
            budget.TransformsSent - beforeBudget.TransformsSent == 4 &&
            budget.DormantQueued.Messages == 1 && budget.DormantQueued.Bytes == 71,
            "Paused, hidden, dormant and budgeted updates were not counted separately.");
        Require(!objects.SendTransforms(server, 806ms, std::span(updates).first(1)) &&
            objects.GetStats(connection).value().SkippedDormant == 3,
            "An entirely dormant frame disappeared from the counters.");
        Require(replicas.SampleTransform(low, latest).value().Position[0] == 5 &&
            replicas.SampleTransform(high, latest).value().Position[0] == 40 &&
            objects.SetRelevant(high, connection, false), "A dormant object consumed the movement budget.");
        pump([&]
        {
            return !copies.contains(high);
        });
        visible.erase(high);
        Require(objects.SetRelevant(high, connection, true), "Failed to restore a sleeping replica.");
        pump([&]
        {
            return visible.contains(high) && replicas.SampleTransform(high, latest);
        });
        Require(replicas.SampleTransform(high, latest).value().Position[0] == 40 &&
            objects.WakeTransform(high) && !objects.IsTransformDormant(high), "Re-entry lost the resting pose.");
        sendUpdate(100);
        Require(replicas.SampleTransform(high, 899ms).value().Position[0] == 40 &&
            replicas.SampleTransform(high, 900ms).value().Position[0] == 100,
            "Interpolated across sleep or ignored the first awake frame.");

        Require(!copies.contains(selectiveId) && !visible.contains(selectiveId) &&
            objects.SetRelevant(selectiveId, connection, true) &&
            objects.SetRelevant(ids.front(), connection, false), "Explicit visibility followed ownership.");
        pump([&]
        {
            return visible.contains(selectiveId);
        });
        Require(replicas.LatestTransformTime() == 900ms &&
            !copies.contains(ids.front()) && !replicas.SampleTransform(ids.front(), {}) &&
            objects.ResolveOwned(ids.front(), connection) == originals.front() && replicas.IsLocalOwner(selectiveId) &&
            handle(*first) == Result::Rejected, "Hiding lost authority, retained history or allowed a replay.");
        visible.erase(ids.front());
        Require(!objects.SetState(ids.front(), Position{6}) &&
            objects.SetRelevant(selectiveId, connection, false), "Failed to update a hidden object.");
        pump([&]
        {
            return !copies.contains(selectiveId);
        });
        Require(positions.size() == 2 && objects.SetRelevant(ids.front(), connection, true) &&
            objects.SetRelevant(ids.front(), connection, true), "Hidden update escaped or re-entry failed.");
        pump([&]
        {
            return visible.contains(ids.front());
        });
        Require(positions == std::vector<float>{2, 4, 6} && replicas.IsLocalOwner(ids.front()) &&
            handle(movement) == Result::Applied && !replicas.SampleTransform(ids.front(), {}),
            "Re-entry lost fields or accepted movement from the previous generation.");
        const std::array frame = {NetworkTransform{.Id = selectiveId}, NetworkTransform{.Id = ids.front()}};
        Require(objects.SetTransformBudget(connection, std::nullopt) &&
            !objects.SendTransforms(server, std::chrono::seconds(1), frame) &&
            handle(TakeData(client, now)) == Result::Applied && replicas.SampleTransform(ids.front(), {}),
            "Re-entry rejected fresh movement.");
        const auto beforePacking = objects.GetStats(connection).value();
        TestQuantization(server, client, objects, replicas, ids.front(), ids[batch], handle, now);
        const auto packed = objects.GetStats(connection).value();
        Require(packed.QuantizedTransforms == 2 && packed.FallbackTransforms == 1 &&
            packed.TransformsSent - beforePacking.TransformsSent == 3 &&
            packed.TransformBatchesSent.Messages - beforePacking.TransformBatchesSent.Messages == 2 &&
            packed.TransformBatchesSent.Bytes - beforePacking.TransformBatchesSent.Bytes == 19 + 2 * 44 + 11 + 60,
            "Incorrect compressed or fallback payload totals.");

        Require(!objects.SetState(ids.front(), Position{5}), "Pending field write failed.");
        originals.front().Destroy();
        Require(!objects.SetRelevant(ids.front(), connection, true) &&
            objects.SetState(ids.front(), Position{}) == std::errc::invalid_argument,
            "Accepted a field on a destroyed object.");
        const auto added = MakeShared<Target>();
        const auto addedId = objects.RegisterReplicated(added, 42, connection);
        pump([&]
        {
            return copies.contains(addedId);
        });
        Require(!copies.contains(ids.front()) && removed == 5 && replicas.IsLocalOwner(addedId),
            "Destroyed server object survived or new owner was lost.");
        Require(positions == std::vector<float>{2, 4, 6} && handle(*field) == Result::Rejected,
            "Redundant or stale field applied.");
        Require(handle(movement) == Result::Applied && !replicas.SampleTransform(ids.front(), {}) &&
            replicas.SampleTransform(ids[batch], {}), "Late movement restored a removed replica.");
        Require(!client.Disconnect(), "Disconnect failed.");
        const auto closed = client.PollEvent();
        Require(closed && handle(*closed) == Result::Applied, "Local disconnect not applied.");
        pump([&]
        {
            return connection == 0;
        });
        Require(copies.empty() && removed == created && !objects.GetOwner(addedId) &&
            handle(*first) == Result::Rejected && handle(movement) == Result::Rejected &&
            !replicas.LatestTransformTime() && !replicas.SampleTransform(ids[batch], {}) &&
            !replicas.RenderTime(now) && !replicas.EstimatedServerTime(now) &&
            replicas.SyncTime(client, now) == std::errc::not_connected,
            "Replica crossed the session boundary.");
        Require(objects.AddConnection(closed->Id) && !objects.GetStats(closed->Id).value().SkippedDormant &&
            objects.RemoveConnection(closed->Id), "New registration inherited previous dormant frames.");
    }

    void TestReplicas()
    {
        ServerNetworkObjects server;
        ClientNetworkObjects client;
        const auto original = MakeShared<Target>();
        const auto other = MakeShared<Target>();
        const auto id = server.Register(original);
        const auto next = server.Register(other);
        const auto replica = MakeShared<Target>();
        Require(!client.Bind(NetworkId::Invalid, replica, true) && client.Bind(id, replica, false),
            "Unexpected replica registration.");
        Require(!client.Bind(id, other, true) && !client.Bind(next, replica, true) && !client.IsLocalOwner(id) &&
            client.FindId(replica) == id && client.Resolve(id) == replica, "Duplicate binding clobbered a replica.");
        Require(client.SetLocalOwner(id, true) && client.IsLocalOwner(id) && !server.ResolveOwned(id, 1),
            "Local ownership affected server authority.");

        WeakPtr<Target> weak = nullptr;
        {
            const auto temporary = MakeShared<Target>();
            weak = temporary;
            Require(client.Bind(next, temporary, true), "Failed to bind after a rejected duplicate.");
        }
        Require(weak.IsExpired() && !client.Resolve(next) && !client.IsLocalOwner(next) &&
            !client.SetLocalOwner(next, true) && client.PruneExpired() == 1, "Replica outlived its owner.");
        Require(client.Unbind(id) && !client.Resolve(id) && client.Bind(next, replica, true),
            "Failed to unbind a live replica.");
        client.Clear();
        Require(!client.Resolve(next) && client.FindId(replica) == NetworkId::Invalid &&
            !client.IsLocalOwner(next) && replica, "Client mappings crossed a session boundary.");
    }
}

int RunNetworkObjectsTests()
{
    TestPrediction();
    TestAuthority();
    TestReplicas();
    TestLifecycle();
    return 0;
}

#if !defined(LIBE_TEST_SUITE)
int main()
{
    return RunNetworkObjectsTests();
}
#endif
