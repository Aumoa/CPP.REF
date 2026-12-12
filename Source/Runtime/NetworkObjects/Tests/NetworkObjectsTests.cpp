#include "NetworkObjects.h"
#include "WeakPtr.h"
#include <stdexcept>

namespace
{
    using namespace libe;

    class Target final : public Object
    {
    };

    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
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
    TestAuthority();
    TestReplicas();
    return 0;
}

#if !defined(LIBE_TEST_SUITE)
int main()
{
    return RunNetworkObjectsTests();
}
#endif
