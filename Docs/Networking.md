# UDP networking

A client and a dedicated server can each own a `libe::UdpSocket`. Add
`"libe.Networking"` to the consuming module's `PrivateDependencies` or
`PublicDependencies` if its public headers expose socket types. This native
module depends on Core and uses Winsock on Windows and POSIX sockets on Unix.
Selecting a Server target alone opens no port.

## Client and server sessions

Include `"UdpSession.h"` for explicit admission and connection tracking. Each
`UdpServer` or `UdpClient` owns a socket for its lifetime. Keep both on their
respective owner threads. No engine loop, worker thread or automatic port
selection policy is required. For a local test, use two objects in one process.

```cpp
#include "UdpSession.h"

using namespace libe;

UdpServer server(Ipv4Endpoint::Loopback(0), 8);
UdpClient client(Ipv4Endpoint::Loopback(0));
if (const auto error = client.Connect(server.GetLocalEndpoint()))
{
    throw std::system_error(error);
}
```

For separate processes, bind the server to a reachable interface and connect
to its actual IPv4 endpoint. The server's second argument limits requests
awaiting a decision, accepted connections awaiting confirmation and connected
peers **combined**. Pass a positive limit. A client can have one pending or
active connection. An optional second argument to `Connect` supplies bytes
copied into the join request. Treat all incoming bytes as untrusted.

Call each owner's `Tick()` once per simulation update and drain its events,
even when a socket operation failed. In this server example the application
supplies `allow`, `handle` and `report`. The client uses the same polling loop
without the admission branch.

```cpp
void UpdateServer(UdpServer& server, auto&& allow, auto&& handle, auto&& report)
{
    if (const auto error = server.Tick())
    {
        report(error);
    }
    while (auto event = server.PollEvent())
    {
        if (event->Type == UdpEventType::ConnectionRequested)
        {
            const auto error = allow(event->Peer, event->Payload)
                ? server.Accept(event->Id)
                : server.Reject(event->Id);
            if (error)
            {
                report(error);
            }
        }
        else
        {
            handle(*event);
        }
    }
}
```

- `Connect` starts sending on the next tick. The client sends a fresh attempt
  number. It must return the server's challenge before the server emits one
  `ConnectionRequested` with a nonzero `UdpConnectionId`. Duplicate requests do
  not repeat the event or renew the handshake deadline. Decisions may span ticks.
- `Accept(id)` starts sending the welcome packet. The client emits `Connected`
  and confirms receipt. The server emits `Connected` on confirmation or the
  first data packet, before any `Data` or `ReliableData` event. Both ends use
  the same ID.
  After their own `Connected`, use `server.Send(id, bytes)` and `client.Send(bytes)`.
  The request and each ordinary data payload may contain 0 to
  `UdpSessionOptions::kMaxPayload` (1176) bytes. Each event owns its payload.
- `Reject(id)`, `server.Disconnect(id)` and `client.Disconnect()` release local
  state and queue `Disconnected` immediately. The peer may see a timeout if
  the notification is lost. Destruction closes the socket silently.
  `UdpEvent::Reason` distinguishes local and remote close, rejection, full
  server, incompatible application protocol and timeout. A client that never
  received a challenge can end with ID zero. Drain events before reconnecting.
- Events describe transitions in order. A peer may already have closed by
  the time a request or data event is handled. Invalid or stale operations
  return `std::errc::not_connected`. Oversized payloads return `message_size`.
  A socket error does not undo a local decision. Check the returned error
  code and keep polling for subsequent transitions.

### Choosing delivery

Use `Send` for an independent update that can be lost, duplicated or received
out of order. It sends immediately and produces a `Data` event. Use
`SendReliable` for a message that must be delivered in order while connected.
The receiver gets a `ReliableData` event with the same owned payload format.
Each connection has one ordered stream in each direction. A gap holds back
later reliable events in that direction only. Ordinary updates can overtake
reliable messages.

After `Connected`, a caller with a pending message can use this pattern on
each update. Retain the message and retry later when the function returns
`false`. Remove it from the application's queue on success.

```cpp
bool TryQueue(UdpClient& client, std::span<const std::byte> message)
{
    const auto error = client.SendReliable(message);
    if (error == std::errc::operation_would_block)
    {
        return false;
    }
    if (error)
    {
        throw std::system_error(error);
    }
    return true;
}
```

Use `server.SendReliable(id, message)` for the reverse direction. Success
means the session copied the bytes. The first send is on the next `Tick`.
Continue ticking and polling both ends. Acknowledgments are internal and
confirm receipt into the peer's stream, which may still be waiting for an
earlier message. Application processing requires its own confirmation when
that distinction matters.

- A reliable message contains 0 to `UdpSessionOptions::kMaxReliablePayload`
  (1168) bytes. Larger messages return `message_size`. There is no fragmentation.
- The send window spans `UdpSessionOptions::kReliableWindow` (16) sequence
  numbers. Each message is acknowledged separately. A gap at the front
  holds the window in place even when later messages are acknowledged.
  A full window returns `operation_would_block` without taking the message.
- Each tick processes incoming acknowledgments before sending outstanding
  messages. Unacknowledged messages retry at `RetryInterval`. A socket error
  is reported by `Tick` and the message remains queued for retry. A receiver
  acknowledges retries without emitting duplicate events.
- If a message remains unacknowledged for `Timeout` from its first attempt,
  the sender ends that connection with `Disconnected` and reason `Timeout`,
  even if heartbeats still arrive. Each end observes its own deadline and may
  disconnect before the other. Disconnect and destruction discard pending
  messages immediately. A message may have arrived even if its acknowledgment
  was lost. Reconnecting starts fresh streams with no cross-session deduplication.

### Typed messages

Include `"UdpMessages.h"` to send one typed value per data event. Declare
the accepted types for each direction in a header shared by both peers.
For example, the client sends a periodic sample and the server sends a
reliable configuration change.

```cpp
#include "UdpMessages.h"

using namespace libe;

struct Sample
{
    static constexpr uint16_t kMessageId = 1;
    static constexpr bool kReliable = false;
    uint32_t Tick = 0;
    float Value = 0;

    void Serialize(Archive& archive)
    {
        archive << Tick << Value;
    }
};

struct SetInterval
{
    static constexpr uint16_t kMessageId = 2;
    static constexpr bool kReliable = true;
    uint16_t IntervalMs = 0;

    void Serialize(Archive& archive)
    {
        archive << IntervalMs;
    }
};

using ToServer = UdpMessages<Sample>;
using ToClient = UdpMessages<SetInterval>;
```

After `Connected`, call `ToServer::Send(client, sample)` or
`ToClient::Send(server, id, interval)`. Both return `std::error_code`.
The type selects `Send` or `SendReliable` with the timing and backpressure
described above. Serialization runs synchronously on a value copy. An
oversized message returns `message_size` before any bytes are sent or queued.

On the server, pass each polled data event to the matching set. The caller
decides what to do when dispatch returns `false`.

```cpp
bool HandleSample(const UdpEvent& event, auto&& record)
{
    return ToServer::Dispatch(event, [&](UdpConnectionId id, const Sample& sample)
    {
        record(id, sample.Tick, sample.Value);
    });
}
```

- For multiple types, use e.g. `UdpMessages<Sample, Status>` with an overloaded
  or generic handler accepting every listed type. The compiler checks ID
  uniqueness within the set. Use stable IDs independent of declaration order.
  The caller selects the set for each direction.
- Dispatch accepts only `Data` or `ReliableData` with a listed ID and matching
  delivery mode. It loads a fresh default-constructed value and checks that
  the entire body was consumed. Unknown IDs, truncated data, invalid archive
  values, trailing bytes and oversize payloads return `false` without a call.
  On success it invokes the handler once with the connection ID and an rvalue
  message, then returns `true`. Move or copy any values needed later. Handler
  exceptions propagate. Dispatch stores no handler and changes no session state.
- Keep serializers free of side effects. Bound any custom lengths before
  allocating or iterating. Throw `std::runtime_error` during loading to reject
  malformed values. Check application-specific ranges and permissions before
  acting on the message. A transport acknowledgment can precede rejection.
- Each payload starts with the two-byte message ID in network byte order.
  The body uses [raw sequential Archive values](Serialization.md#choosing-a-format)
  with little-endian numbers, without a schema header. Use fixed-width fields.
  The maximum body is 1174 bytes for ordinary messages or 1166 for reliable
  messages. Strings use an eight-byte length and two bytes per UTF-16 unit.
- Change `UdpSessionOptions::ProtocolVersion` on both peers for incompatible
  message layouts, ID reuse or delivery changes. The application owns this
  version. The archive version defaults to zero. Raw payloads have no separate
  marker, so keep a consistent framing convention for each direction.

### Timing and limits

Both constructors take an optional trailing `UdpSessionOptions`. Set
`ProtocolVersion` identically for peers using the same application format.
The default retry interval is 250 ms, the heartbeat interval is 1 second
and the timeout is 10 seconds. Intervals must be positive and shorter than
the timeout. Invalid options or zero capacity throw `std::invalid_argument`.
The timeout bounds the whole handshake on each end. After connection it
measures time since the last matching heartbeat, ordinary data packet, new
reliable message or new acknowledgment. The send deadline above is independent.

Use the default steady clock or supply a nondecreasing time point to
`Tick(now)` consistently. Each tick expires old state before reading up to 64
datagrams, including invalid ones. Unconfirmed challenges have a separate
bounded queue. A tick with undrained events returns `operation_in_progress`
without advancing. This keeps a stalled consumer from accumulating events.

The session header occupies 24 bytes of a 1200-byte datagram. It includes a
wire format marker, message kind, application protocol version, attempt and
connection ID in network byte order. Reliable data and its acknowledgment
add an 8-byte sequence number. The wire marker is now version 2. Upgrade both
ends together. Version 1 peers silently discard the new format and time out,
regardless of the application `ProtocolVersion`.

Peer endpoint, attempt and connection ID must match after the challenge.
This separates old connections on reused ports.
These values are visible on the wire. The protocol provides no account
authentication, encryption, packet integrity or cryptographic replay
protection. The fixed retry interval and bounded window provide no adaptive
congestion control. Keep credentials out of these packets. Application
admission policy, replication and Steam integration remain outside this module.

## Network profiling

Read snapshots by value on the owning thread. Sampling never resets a counter
or sends a packet. Take differences between two samples over a measured interval.
For example, keep the initial values outside the server loop and call the lambda
after ticking the session and flushing replication.

```cpp
using Clock = std::chrono::steady_clock;
auto previousTime = Clock::now();
auto previous = server.GetTraffic();
auto sample = [&]()
{
    const auto now = Clock::now();
    const std::chrono::duration<double> elapsed = now - previousTime;
    if (elapsed.count() < 1.0)
    {
        return;
    }

    const auto current = server.GetTraffic();
    const auto bytes = current.SentBytes - previous.SentBytes;
    const auto packets = current.SentPackets - previous.SentPackets;
    ReportEgress(static_cast<double>(bytes) / elapsed.count(), packets);
    previousTime = now;
    previous = current;
};
```

`ReportEgress` is an application callback taking bytes per second and the
packet count over the interval. Use socket totals to include short connections
that start and end between samples.

| Query | Scope | What it measures |
| --- | --- | --- |
| `server.GetTraffic()`, `client.GetTraffic()` | Lifetime of the socket | `SentPackets`, `SentBytes`, `ReceivedPackets`, `ReceivedBytes` for successful socket operations, including handshake, close and incoming packets later discarded by the session. Oversized datagrams that fail the socket read are excluded. |
| `server.GetStats(id)`, `client.GetStats()` | Only while connected | `Traffic` for data, reliable data, ACKs and heartbeats, including the first confirmation. Matching duplicates cost traffic even when they never raise an event. A stale connection ID or a reliable message outside the receive window contributes only to socket totals. |
| `objects.GetStats(id)` | From `ServerNetworkObjects::AddConnection` to `RemoveConnection` | Reliable replication queued by `Flush` and ordinary movement sent by `SendTransforms`. Time probes and application messages are excluded. |

Both `GetStats` queries return `std::nullopt` outside their respective
lifetimes. Capture the final replication snapshot before removing a connection.
Start a fresh baseline for each new connection. The session drops peer stats
when it closes the connection, before the disconnect event is polled.

Socket and peer bytes include the 24-byte session header and the extra 8 bytes
on reliable data and ACKs. They exclude UDP, IP and lower-layer overhead.
A successful send means the socket accepted the datagram. It can still be
lost on the way. `ReliableRetransmissions` and `RetransmittedBytes` count
successful repeat sends of previously sent reliable data and are already in
`Traffic`. `ReliableWindowUsed` is the current number of occupied send slots,
including queued data and later acknowledgments held behind an earlier gap.
Compare it directly with `UdpSessionOptions::kReliableWindow`.

### Replication breakdown

Each message group reports `Messages` and `Bytes` for the encoded payload,
including the message ID and excluding session headers. These figures explain
part of session traffic. Adding them to socket totals would count bytes twice.

- `LifecycleQueued` covers creation, ownership and removal. Each create
  batch counts as one message regardless of the number of objects. `FieldsQueued`
  covers state fields and `DormantQueued` covers reliable resting poses.
  Each counts once on admission to the reliable send window. Coalesced writes,
  blocked attempts and later retransmissions do not increase these counts.
- `TransformBatchesSent` measures ordinary packets accepted by the socket.
  `TransformsSent` counts the records in them. `QuantizedTransforms` and
  `FallbackTransforms` count the compressed and out-of-range records from
  calls that opted into quantization.
- For each valid frame and registered peer, each submitted record ends up
  in exactly one of the following counters, in processing order.
  `SkippedDormant` counts sleeping inputs, `SkippedPaused` counts remaining
  inputs when the budget is zero, `SkippedOutsideView` counts hidden or
  pending-create objects, and `SkippedOverBudget` counts eligible records
  that lost priority selection. Selected records contribute to
  `FailedTransforms` on local failure or `TransformsSent` on success.
  An invalid frame leaves the counters unchanged. Sleeping objects omitted
  by the caller never reach the profiler.

## Dedicated server process test

Run [TestDedicatedServer.py](../Scripts/TestDedicatedServer.py) from the
engine root with Python 3.9+, the native build prerequisites and .NET 11.
Use `python3` on Linux. The first invocation builds both Release targets
of the [test project](../Tests/DedicatedServer/ServerProcess.libeproj).

```sh
python Scripts/TestDedicatedServer.py
python Scripts/TestDedicatedServer.py --skip-build
```

On Windows and Linux x64 the driver starts one `ProbeServer` process and
two independent `ProbeClient` processes. The Server target uses the normal
[Launch entry point](PlatformBootstrap.md#dedicated-server) and managed
startup. Launch loads the scene from Build Settings. The Configure hook
adds a tick-enabled actor that checks the scene's mesh geometry, verifies
that the material is absent and registers the loaded actor for replication.
It publishes its ephemeral loopback port in BeginPlay. The clients use
only the native networking and object APIs and require no display.

The first connection owns the loaded actor and the other observes it.
Both must verify the scene's Z coordinate, see movement across two ticks
and report the replicated revision before the server advances.
At revision 1 the server disconnects the owner while
the observer stays connected. The owner rejoins on the same socket with a
fresh session ID and recovers the same actor ID, revision, ownership and
advancing position. Both clients must confirm revision 2.

The actor calls `Engine::RequestExit()` with both peers connected. Linux
also runs a session where the driver sends SIGTERM at that point.
EndPlay disconnects both peers and unregisters the actor. Success requires
remote disconnects, cleared replicas, completion of EndPlay and zero exit
codes from all three processes. Each run has a 30-second deadline after
the build. The actor, role assignment and port belong to this fixture.
Launch opens no sockets itself.

### Restart after abrupt server loss

The same commands include a restart scenario on both platforms. Once
both clients have reported revision 1 and moving replicas, the driver
kills its own loopback server without EndPlay. It leaves the port vacant
until both clients report `Disconnected(Timeout)` with the default
10-second timeout. Each client checks destruction of its replica and
removal of its ownership, transform history and connection statistics.
During the outage the probe keeps ticking through connection reset or
refusal errors from traffic to the closed UDP port.

Both client processes reuse their original sockets and object registries.
They call `Connect` again while the driver starts a fresh server on the
same port. Each must obtain a new session ID, recreate the same numeric
object ID at revision 0 and receive moving samples on the new timeline.
The first server offsets sample timestamps by one hour so leftover
history would mask the replacement's samples. The replacement repeats
the normal owner rejoin and clean shutdown checks. Roles are assigned
by arrival order on each server. The test covers a fresh simulation.
Process supervision, reconnect policy and restoring saved game state
remain application and deployment responsibilities.

### Relocated server package

```sh
python Scripts/TestDedicatedServer.py --package
python Scripts/TestDedicatedServer.py --package --skip-build
```

`--package` runs BuildTool's [package command](NativeBuild.md#standalone-game-packages)
for `ProbeServer` and builds the separate client. The second command reuses
the existing package and client. The runner copies the entire Release
directory to a temporary location under the test project's `Artifacts/Tests`.
It checks the assemblies listed in the dependency manifest, the cooked
scene and the referenced box mesh. Extra assets, shaders and PDB files
fail the check. The same process test then starts the relocated executable
with an empty working directory, empty PATH and no display or development
library search paths. The temporary copy is removed after the run.

To deploy the probe, copy the contents of
`Tests/DedicatedServer/Artifacts/Packages/ProbeServer/<Platform>/x64/Release/`
as a unit. Keep `Managed/` next to `Probe.Server/` and keep the host
library and `GameContent/` beside the executable. This managed target
requires the x64 .NET 11 runtime on the host. The SDK is only needed for
building. Windows also needs the MSVC runtime. Linux needs compatible
system libraries and executable permissions. The test server waits for
both probe clients to complete its shutdown sequence. Release server
[debug symbols](NativeBuild.md#release-server-symbols) stay in the project's
`Artifacts/Symbols/` tree. Linux packaging requires GNU `objcopy` on the
build host.

### Dedicated server crash dump test

Run this opt-in test with 64-bit Python 3.9+ on Windows or Linux x64.
It deliberately terminates a temporary copy of the Release `ProbeServer`.
The default invocation builds the package first. Use `--skip-build` with
the matching source checkout, package and [symbol archive](NativeBuild.md#release-server-symbols).

```sh
python Scripts/TestServerCrash.py
python Scripts/TestServerCrash.py --skip-build
```

The runner checks the hashes of every deployed file and the archived native
symbols before starting the child. Only the test target recognizes
`LIBE_PROBE_CRASH=1`. After managed startup and scene initialization, the
third simulation tick triggers an illegal instruction. A timeout, normal
shutdown, unexpected exit code, missing dump or incorrect source line fails
the test. The normal process test clears this flag in its child environment.

* Windows uses a test-only vectored exception handler to write a minidump
  before the managed host terminates. It lets exception processing continue.
  The runner reads the exception address and module base from the dump
  and resolves the fault with DbgHelp and the verified PDB.
* Linux uses the .NET 11 runtime's `createdump` helper and requires GDB.
  The host must allow the helper to inspect the child. The runner checks
  for `SIGILL` and uses the archived `.debug` file to resolve the interrupted
  frame below the runtime signal handler. The top frame can be the runtime
  waiting for its dump helper.

The runner removes the temporary deployment and its dump on exit. Add
`--keep-dump` to keep the dump under `Tests/DedicatedServer/Artifacts/Tests/Crash-*/`.
Keep it private because it can contain process memory. Record the printed
archive ID with the dump. The test leaves system crash policies unchanged.
It covers this native fault in the managed probe. Production collection
and retention remain deployment decisions.

## Dedicated server load benchmark

Run [BenchmarkNetwork.py](../Scripts/BenchmarkNetwork.py) with Python 3.9+
and the normal BuildTool prerequisites on Windows or Linux x64. Use
`python3` on Linux. The first command builds the Release `NetworkBenchmark`
Server target. Reuse that executable for subsequent comparisons.

```sh
python Scripts/BenchmarkNetwork.py --clients 4 16 --actors 64 256
python Scripts/BenchmarkNetwork.py --skip-build --clients 16 --actors 256 --mode full quantized
python Scripts/BenchmarkNetwork.py --skip-build --clients 16 --actors 256 --budget 64
```

Each combination starts a fresh native server and a separate process running
all clients on ephemeral IPv4 loopback sockets. The server uses a native
entry point to time the complete update around `Engine::Tick`. During join,
warmup and measurement the server uses the same `PlatformProcess::SleepUntil`
and [30 Hz cap](PlatformBootstrap.md#dedicated-server) as the default Launch
loop. The benchmark runs without Launch, managed scripts or physics. Every actor ticks,
moves along one axis and is relevant to every client. Each client retains
and decodes replicas and sends a synthetic 16-byte input at most 30 times
per second once its view is complete. The server validates and counts inputs.
The workload excludes gameplay logic and rendering.

Choose 1–32 clients, 1–1024 actors and 30–2592000 measured `--ticks` (150 by
default). The default uses quantized movement for every actor. A positive
`--budget` caps the number sent to each client per tick. A smaller budget
reduces how often each actor gets a fresh sample. The driver checks that
each peer sent input during measurement, the server submitted the expected
transform count and format, and every client received movement before close.
Connection loss, decode errors and a join exceeding 60 seconds fail the run.

The script prints the CSV path under `Artifacts/Benchmarks/Network/`.

| Column | Interpretation |
| --- | --- |
| `join_s` | Time from publishing the port through client startup, admission, initial creation ACKs and first input from every client. |
| `elapsed_s`, `hz` | Wall time and achieved tick rate after joining and 30 warmup ticks, including waits. |
| `mean_ms`, `p95_ms`, `max_ms`, `overruns` | Active wall time for session processing, scene tick, snapshot collection, flush and send. P95 uses nearest rank. Overruns count updates taking more than the 33.33 ms interval. |
| `wait_ms`, `wake_late_ms` | Mean wait per measured tick and the portion past the deadline when work finished on time. |
| `peak_mib` | Server process peak working set on Windows or peak resident set on Linux through measurement, including startup. |
| `tx_bytes_tick`, `tx_bytes_s`, `rx_bytes_s`, `tx_packets_s`, `rx_packets_s` | Server socket deltas over measured ticks only, with session framing and heartbeats. Compare bytes per tick when achieved rates differ. |
| `batches_sent_incl_warmup`, `batches_received_incl_warmup` | Transform datagrams accepted by the server socket and decoded across clients, including warmup. A gap can indicate loss even on loopback. |

The two processes share host resources. Repeat runs on the intended host
and check batch delivery and achieved rate before estimating capacity.
Account separately for startup traffic, network headers, latency and the
cost of the actual simulation.

### Sustained load and repeated connections

Use the same Release build for both checks. At 30 Hz, 18000 measured
ticks take about ten minutes and 2592000 take at least 24 hours.

```sh
python Scripts/BenchmarkNetwork.py --clients 16 --actors 256 --ticks 18000 --sample
python Scripts/BenchmarkNetwork.py --skip-build --clients 16 --actors 256 --churn 10000
```

`--sample` keeps the same sessions throughout the load run. It adds separate
server and client process CSVs under `Artifacts/Benchmarks/Network/`. Each
records elapsed seconds, resident bytes and Windows handles or Linux file
descriptors at the first update, about every five seconds and at completion.
The client process includes all simulated clients. Sampling and file writes
contribute to measured time. The server allocates eight bytes of timing
storage per measured tick up front. Compare memory at equal run lengths.
The server checks input from each client in 150-tick windows, combining any
short remainder with the last window. After first motion, five seconds
without another batch on an active client fails the sampled run.

`--churn` runs a separate lifecycle test for 2–100000 cycles. It needs at
least one object per client and takes no `--ticks`, `--sample`, `--mode` or
`--budget`. One process drives a persistent server and all clients over real
loopback sockets. It retains the same registries, client ports and original
objects. Each cycle fills every connection slot, checks replica creation
and local ownership, sends a quantized frame and confirms one reliable
input per client against its owner and cycle number. The driver advances
as soon as each phase completes, independently of simulation tick rate.

Roughly half the clients leave in alternating groups. Every tenth cycle
and the last cycle drain everyone. Both ends initiate closes. On the
penultimate cycle one client stops processing packets through the default
ten-second timeout and reconnects in the final cycle. Unexpected exits,
stalled phases, stale ownership, leftover session or replica state and
unbalanced lifetimes fail the run. The live object count uses destructors
in addition to the create and destroy callback counts.

The churn CSV records cumulative admissions, exits by initiator, timeouts
and replica counts after each cycle alongside combined process resources.
Compare rows where `created == destroyed` to track memory after all peers
leave. The original objects and sockets remain live at these points. Heap
retention and OS paging can affect resident memory. Investigate sustained
growth separately from the lifetime checks.

### Replication under impaired links

```sh
python Scripts/BenchmarkNetwork.py --clients 16 --actors 256 --churn 1000 --impaired 42
```

Add `--impaired SEED` to churn to keep a separate loopback relay per
client across reconnects. Each direction applies 35 ms delay with ±15 ms
jitter, 10% loss, 5% duplication and a 15% chance of an extra 90 ms delay
for reordering. Seeds start at the supplied value (1–4294967295) and
increment per client. A seed repeats the relay decisions for the same
packet sequence. OS scheduling and socket delivery can still vary.
The driver advances session and relay time together in 10 ms steps,
including the silent peer timeout. CSV `elapsed_s` measures wall time.
Use the separate paced benchmark to measure throughput.

Every cycle, returning clients must recover the previous revision of a
field on the first object. The server then transfers each owned object
to the next client, advances the revision and streams fresh quantized
frames at 40 ms intervals. The first object's position encodes the cycle
and frame number. Each client must reach at least frame four of the new
cycle without going backwards. Missing individual frames are allowed.
The driver verifies every client’s ownership view against server authority
before confirming the reliable inputs. It fails on relay queue overflow,
unexpected timeouts or failure to converge.

The extra CSV columns count incoming relay packets, losses, duplicates,
packets selected for extra delay (actual arrival order can vary), reliable
retransmissions and `close_timeouts` across both directions. This last
count records remote timeouts after the relay lost the initiator's close
packet. These exits stay attributed to the initiator. The `timeouts`
column counts only the deliberate silent peer.

## Local network simulation

Include `"UdpSimulator.h"` to exercise real UDP sessions over an impaired
loopback link. Bind both ends to `127.0.0.1` and create one relay per client.
Each relay owns an ephemeral socket. The server sees that relay as the peer
for the lifetime of the connection. Ordinary connections use the server
address directly and have no simulator work or wire changes.

```cpp
using namespace libe;
using namespace std::chrono_literals;

UdpServer server(Ipv4Endpoint::Loopback(0), 1);
UdpClient client(Ipv4Endpoint::Loopback(0));
const UdpSimulationOptions options
{
    .ClientToServer =
    {
        .Delay = 35ms,
        .Jitter = 15ms,
        .LossRate = 0.10f,
    },
    .ServerToClient =
    {
        .Delay = 50ms,
        .DuplicateRate = 0.05f,
        .ReorderRate = 0.15f,
        .ReorderDelay = 90ms,
    },
    .Seed = 42,
};
UdpSimulator sim(client.GetLocalEndpoint(), server.GetLocalEndpoint(), options);
if (const auto error = client.Connect(sim.GetLocalEndpoint()))
{
    throw std::system_error(error);
}
```

On the owning thread, tick the client, drain its events, call
`sim.Tick(now)`, tick the server, drain its events (including admission)
and call `sim.Tick(now)` again. Check each error code. Use the same
nondecreasing steady clock for all three. A backward simulator tick returns
`invalid_argument` without consuming traffic. Delays start when the relay
reads the datagram. Delivery happens on the first tick at or after the
deadline with remaining send capacity. Destroying the relay discards queued
packets. Keep it alive while testing disconnects.

- The default link forwards without impairment. Rates are probabilities
  from 0 to 1 and durations are whole milliseconds from zero to one hour.
  Invalid options, identical endpoints, zero ports and addresses other than
  `127.0.0.1` throw `std::invalid_argument`.
- Each direction draws independently. After loss, surviving packets get
  `Delay` plus uniform jitter in `[-Jitter, +Jitter]`, clamped at zero.
  `ReorderRate` selects packets to hold for another `ReorderDelay` so that
  later packets can pass them. Overtaking depends on packet spacing.
  `DuplicateRate` adds one copy with the same deadline. Equal deadlines
  preserve receive order. This applies to handshake, data, acknowledgments
  and control traffic alike.
- For a given seed and receive sequence per direction, the relay repeats
  its decisions. Real OS delivery and polling cadence still affect the
  sequence. For reproducible tests, wait for `Received` at a fixed logical
  time before advancing it.
- Each tick reads at most 64 datagrams including ignored sources and
  oversized packets (over 1200 bytes). Each direction queues up to 512
  copies and forwards up to 128 per tick. Full queues drop incoming copies.
  A socket send error leaves the packet queued for the next tick.
- `sim.GetStats().ClientToServer` and `.ServerToClient` report totals since
  construction. `Received` counts valid source and size, `Lost` counts
  simulated loss, `ExtraDelayed` counts selections for reordering and
  `Duplicated` counts extra copies before queue limits. For each direction,
  `Received + Duplicated == Lost + QueueDrops + Forwarded + Pending`.
  `Forwarded` counts successful socket sends.

## Network object identity and authority

Add `"libe.NetworkObjects"` to the consuming module and include
`"NetworkObjects.h"`. This optional native module depends on CoreObject,
Networking and Numerics. UDP sessions can still run independently. An Actor, Component
or other live `Object` created with `MakeShared` can have one ID per registry.
Use the registries on the Object owner thread.

### Server

Keep one `ServerNetworkObjects objects` for the simulation. Feed it the
server's events in order. Call `objects.AddConnection(event.Id)` on
`Connected` and `objects.RemoveConnection(event.Id)` on `Disconnected`.
Admission alone grants no ownership. Removal revokes every assignment to
that connection while preserving the objects and their IDs. The application
decides whether to keep, transfer or destroy them.

```cpp
#include "NetworkObjects.h"
#include "UdpMessages.h"

using namespace libe;

struct Command
{
    static constexpr uint16_t kMessageId = 3;
    static constexpr bool kReliable = true;
    NetworkId Target = NetworkId::Invalid;

    void Serialize(Archive& archive)
    {
        archive << Target;
    }
};

bool HandleCommand(ServerNetworkObjects& objects, const UdpEvent& event, auto&& apply)
{
    bool authorized = false;
    const bool decoded = UdpMessages<Command>::Dispatch(event, [&](UdpConnectionId sender, const Command& command)
    {
        if (auto target = objects.ResolveOwned(command.Target, sender))
        {
            authorized = true;
            apply(sender, target);
        }
    });
    return decoded && authorized;
}
```

- `const auto id = objects.Register(actor, connection)` assigns an ID to
  a live object. Omit the connection for an object with no client owner.
  Registration returns `NetworkId::Invalid` for destroyed objects, duplicates,
  unknown nonzero owners or exhausted IDs. IDs are nonzero 64-bit values,
  never recycled within this registry. Keep the registry alive while
  connections can still send references to its IDs.
- `objects.SetOwner(id, connection)` transfers ownership immediately.
  Pass zero to revoke it. `GetOwner(id)` returns zero for absent, destroyed
  or unowned objects. Only a nonzero current owner can pass `ResolveOwned`.
  Use the sender supplied by dispatch. Never accept a claimed sender in
  message bytes. Check type, permissions and input ranges in `apply`.
  Recheck ownership when executing deferred work. A successful decode
  alone says nothing about authorization.
- `objects.Unregister(id)` forgets a mapping. Registering the same live
  object again issues a fresh ID. IDs belong to a running simulation and
  are unsuitable as persistent asset or account identifiers.

### Client and shared lifetime

Keep one `ClientNetworkObjects replicas` per server session. For manual
registrations, send the ID and the recipient's ownership flag in an
application-defined reliable message. The client supplies the local object and calls
`replicas.Bind(id, actor, isLocalOwner)`. Zero IDs, destroyed objects, occupied
IDs and already-bound objects are rejected without replacing any mapping.
Apply ordered server changes with `SetLocalOwner(id, isLocalOwner)` and
`Unbind(id)`. In a manual-only session call `Clear()` on disconnect.
Use `IsLocalOwner(id)` to choose
local input or presentation. Only the server can authorize a request.
For automatic lifecycle delivery use the opt-in API below.
Ordinary traffic may arrive before a reliable binding. Discard or defer
unresolved updates according to application policy.

Both registries use [weak references](ObjectLifetime.md). `FindId(actor)`
returns the local mapping or `NetworkId::Invalid`. `Resolve(id)` returns a
retained `SharedPtr<Object>` or an empty handle. Destruction immediately
blocks resolution and ownership checks. Explicitly remove bindings when
objects leave the simulation. Call `PruneExpired()` after batches of
destructions to reclaim any remaining expired entries. It returns the
number removed. Lookups are average constant time. Pruning and disconnect
revocation scan the registry.

### Synchronizing creation and removal

By default, `RegisterReplicated` makes an object relevant to every connection.
See [per-connection relevancy](#per-connection-relevancy) for selective replication.
Plain `Register` stays local. Keep the same server registry and UDP server for
the lifetime of the simulation. Continue calling `AddConnection` and
`RemoveConnection` as above.

```cpp
constexpr uint16_t kMarkerType = 1;
const auto id = objects.RegisterReplicated(marker, kMarkerType, connection);
if (id == NetworkId::Invalid)
{
    throw std::runtime_error("Cannot register marker.");
}
```

Call `objects.Flush(server)` on every update after draining server events and
applying simulation changes. It queues reliable messages for the next UDP
tick. When a window fills, other connections still progress. Keep ticking
and flushing to resume delivery.

```cpp
const auto error = objects.Flush(server);
if (error && error != std::errc::operation_would_block)
{
    report(error);
}
```

A stale peer with work to send can return `not_connected`. Success means
all current changes fit in the transport queues. It does not confirm
creation on clients.

- A new connection receives its relevant live set in increasing ID order. Changes are
  compared with the last queued view of each peer. An object removed before
  its creation could be queued for that peer is skipped. Once queued, a create
  precedes its removal. Multiple owner changes between flushes can coalesce.
- `Flush` packs up to 105 creations per reliable slot for each recipient.
  This also applies to new spawns and re-entry. The last partial batch goes
  out in the same flush. A full window leaves the entire blocked batch pending.
  The next flush rebuilds it from current relevance and ownership. Generations,
  field queues and movement eligibility advance only after successful admission.
- `SetOwner` updates only the local ownership flag for affected recipients.
  `Unregister` schedules removal. `Flush` also collects expired replicated
  objects, including explicit destruction and release of the last owner.
  The server retains an ID, generation and ownership flag per announced object per peer.
  It scans replicated objects for expiry once per flush.
- Reserve server-to-client message ID `kNetworkObjectMessageId` (65535).
  Choose stable nonzero 16-bit application type IDs on both ends. Update
  `ProtocolVersion` when adding this protocol or changing the type catalogue.
  **Rebuild both ends and increment the application's `ProtocolVersion`
  when migrating from single-create-only peers.** An older client cannot
  decode a create batch. The UDP session framing is unchanged.
- A single create (8) retains the 64-bit network ID, type ID, 64-bit generation
  and local ownership bool. A create batch (12) carries a one-byte count
  (2–105) and the first 64-bit generation. Each 11-byte record holds a
  64-bit network ID, 16-bit type ID and local ownership bool. IDs increase
  within the batch and can have gaps. Generations advance by one per record.
  Ownership (2) carries the ID and bool, and remove (3) carries only the ID.
  Field updates (4) are opt-in as
  described below. [Dormant transforms](#transform-dormancy) use a separate
  reliable record (10). There is no snapshot completion event.

On the client, pass **all** events from one session to `Handle` in polling
order, including `Connected` and `Disconnected`. For example, a Scene can
retain the local Actors and release them on removal.

```cpp
auto create = [&](NetworkId, uint16_t typeId) -> SharedPtr<Object>
{
    if (typeId != kMarkerType)
    {
        return nullptr;
    }
    return scene->CreateActor();
};
auto destroy = [&](NetworkId, const SharedRef<Object>& object)
{
    scene->DestroyActor(libe::dynamic_pointer_cast<Actor>(object));
};

while (auto event = client.PollEvent())
{
    const auto result = replicas.Handle(*event, create, destroy);
    if (result == NetworkObjectResult::Ignored)
    {
        handleApplicationEvent(*event);
    }
    else if (result == NetworkObjectResult::Rejected)
    {
        reportProtocolError();
    }
}
```

`Handle` returns `Applied` for successful session transitions and lifecycle
changes. Observe the original event too if the application needs connection
notifications. Unrelated payloads return `Ignored`. Malformed lifecycle data,
wrong sessions, duplicate live IDs, replayed generations, failed factories and capacity violations return
`Rejected`. Treat rejection as a synchronization failure and disconnect,
drain events and rejoin to rebuild the view. Transport ACKs do not retry a
rejected change. The default client allows creation up to 4096 total bound
objects including manual bindings. Pass a different limit to the constructor.

One `Handle` call can invoke `create` multiple times in ID order. The client
checks the whole batch for malformed records, existing IDs, generation
range and available capacity before calling the first factory. If a factory
fails, the registry unbinds the earlier creations in that batch in reverse
order and calls `destroy` for each still-live one before returning `Rejected`.
This leaves earlier packets intact. Application side effects outside those
callbacks remain the application's responsibility.

Callbacks run synchronously. Return a fresh live object retained by the
application, or null for an unsupported type. A sole temporary strong reference
is rejected because it would expire on return. Keep callbacks nonthrowing and
avoid mutating the registry from inside them. The registry binds after
creation and unbinds before destruction. On disconnect it clears the session
and calls `destroy` for every still-live automatic replica. Manual bindings
are forgotten without a callback. Do not call `Unbind` on automatic replicas.
`Clear()` and registry destruction discard mappings silently. Drain the local
disconnect event before shutdown if callbacks are needed.

### Per-connection relevancy

The server chooses which connections receive a replica. The application decides
when visibility changes. Apply the initial policy after `AddConnection` and
before the first `Flush` for that connection.

```cpp
// All connections see the public object unless excluded.
const auto publicId = objects.RegisterReplicated(marker, kMarkerType);
objects.SetRelevant(publicId, connectionA, false);

// Only connections selected by the application see this object.
const auto privateId = objects.RegisterReplicated(other, kMarkerType, owner,
    NetworkRelevancy::Explicit);
objects.SetRelevant(privateId, connectionA, true);
```

After flushing this view, move the replica to another connection on a later tick.

```cpp
objects.SetRelevant(privateId, connectionA, false);
objects.SetRelevant(privateId, connectionB, true);
```

- `NetworkRelevancy::All` is the default. `Explicit` starts hidden even for the
  owner. `SetRelevant` returns false for unknown connections or objects,
  expired objects and local-only registrations. Repeating a valid setting
  succeeds. The server stores only exceptions to the registration default.
  Removing the connection or registration discards its exceptions.
- `Flush` compares the desired view to the last queued one. Leaving the view
  queues removal and releases the client's binding and sample history when
  handled. The server keeps the object, owner and current fields. Re-entry
  queues creation with the same ID, a fresh generation, current ownership
  and a full set of latest fields. The normal `create` and `destroy` callbacks
  can therefore run multiple times for one ID. Discard local prediction
  history when destroying its replica.
- Changes can coalesce until queued. Already queued messages can still
  arrive in reliable order. While removal is blocked, the server suppresses
  new motion for that object. Resume sending periodic snapshots after entry.
  A client ignores snapshots from a different generation, even when an
  unordered packet crosses a removal and a new creation.
- Ownership and relevancy are independent. Hiding does not revoke
  `ResolveOwned` or filter application messages. Check authorization separately.
- **Rebuild both endpoints and increment the application's `ProtocolVersion`**
  when migrating from the earlier object protocol, including default `All`
  registrations. Actions 8 and 9 replace 1 and 5. The UDP session format is
  unchanged. Each successful create advances a per-connection generation
  starting at one. Ordered ownership, field and removal messages use the
  active binding for their ID.

### Replicating object state

Use a field for a value that should survive a late join, such as the last
position of a marker. Give each field type a stable nonzero `uint16_t`
`kFieldId` unique across the receiving catalogue. A field can group values
that must be applied together. Its default-constructed value must be readable
with the same sequential archive layout used to write it. Use fixed widths
and keep serializers free of side effects. Update the session
`ProtocolVersion` when enabling fields or changing the catalogue or layout.

```cpp
struct MarkerPosition
{
    static constexpr uint16_t kFieldId = 1;
    Vector3f Position;

    void Serialize(Archive& archive)
    {
        archive << Position[0] << Position[1] << Position[2];
    }
};
```

On the server, publish an initial value after `RegisterReplicated` and update
it as the simulation changes. Continue calling `Flush(server)` each tick.

```cpp
const MarkerPosition position
{
    .Position = marker->GetTransform().Position,
};
if (const auto error = objects.SetState(id, position))
{
    report(error);
}
```

On the client, use the typed `Handle` overload for every event in the same
loop as above. It also handles creation, ownership and removal. List additional
types as `Handle<MarkerPosition, OtherField>` and supply an overloaded or
generic callback. The application validates which fields belong to each
object and any domain constraints before mutation.

```cpp
auto apply = [](NetworkId, const SharedRef<Object>& object, const MarkerPosition& value)
{
    const auto actor = libe::dynamic_pointer_cast<Actor>(object);
    const auto& p = value.Position;
    if (!actor || !std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]))
    {
        return false;
    }
    actor->GetTransform().Position = p;
    return true;
};
const auto result = replicas.Handle<MarkerPosition>(event, create, destroy, apply);
```

- `SetState` copies the serialized value immediately and returns an error
  code. Unknown, local-only and expired objects return `invalid_argument`.
  A field message uses the existing reliable object ID prefix, action 4,
  the network ID, a 16-bit field ID and up to 1155 bytes of value data.
  Oversize writes return `message_size` and preserve the previous value.
- Each object keeps its latest published fields until removal. Publish an
  explicit default to reset a value. The engine never scans Actor properties.
  Each field counts as one reliable message. Newly relevant peers receive current values
  after creation. Fields may arrive on different ticks. Already queued values
  precede subsequent updates and removal.
- `Flush` prioritizes lifecycle changes. For peers with pending changes it
  compares serialized fields against the last values queued for that peer,
  resuming at the blocked field when the send window fills. Identical bytes
  are skipped, including changes reverted before queueing. The server shares
  immutable packets between peers on the same version. Intermediate writes
  can coalesce. Use explicit messages for events that must all be observed.
  This path shares the reliable stream's capacity and delays. It provides
  no movement prediction or interpolation.
- The callback runs synchronously for a live automatic replica after complete
  decoding into a temporary. Return `true` on success. A false return, missing
  binding, unlisted field, malformed payload or use of the lifecycle-only
  overload for a field yields `Rejected`. Handle this as a synchronization
  failure as above.

### Streaming transforms

Use `SendTransforms` for frequently refreshed motion. On the server call
`Flush(server)` first, then send one frame at the application's chosen rate.
The frame can contain any subset of live `RegisterReplicated` objects. Include
stationary objects periodically so late joiners and clients that missed the
last update can recover their current pose, or explicitly put their
[transforms to sleep](#transform-dormancy).
Keep authoritative simulation and presentation separate. Avoid writing the
same property from a reliable field and the motion stream.

```cpp
// serverTime is elapsed simulation time in whole milliseconds.
const std::array snapshots =
{
    NetworkTransform
    {
        .Id = id,
        .Value = actor->GetTransform(),
        .Continuity = continuity,
    },
};
if (const auto error = objects.SendTransforms(server, serverTime, snapshots))
{
    report(error);
}
```

- Use a nonnegative, strictly increasing time per nonempty call on this
  registry. Duplicate IDs, invalid registrations, invalid times, nonfinite
  components and zero quaternions return `invalid_argument` before any send.
  Empty frames do nothing. The server sorts a copy, normalizes rotations
  and packs each peer's relevant records into batches after their reliable
  creation has been queued, subject to any [transform budget](#transform-budgets-and-priorities).
  A full reliable window still allows movement.
- Ordinary UDP sends happen immediately. A socket error can mean partial
  delivery across batches or peers. The timestamp is consumed. Continue
  with the next frame. The server retains no ordinary samples or retransmission queue.
- Both `Handle` overloads buffer movement automatically. A valid packet
  returns `Applied` even if every record was skipped. The client skips
  unknown, manual or expired objects and timestamps at or before the newest
  sample **for that object**. A packet arriving before creation is discarded
  for that object. Invalid batches return `Rejected` without partial updates.
- Each live moving replica keeps up to 32 samples. `SampleTransform` returns
  an empty optional until a sample arrives or after removal. It holds the
  nearest endpoint outside the buffered range. Within the range it linearly
  interpolates position and scale and takes the shorter quaternion arc.
  Increment the object's `uint32_t Continuity` on each teleport or coordinate
  space change. Keep that value on subsequent frames. Between different
  values the previous pose holds until the newer sample's time.

Use [adaptive playback](#server-time-and-adaptive-playback) or supply your
own render time. `LatestTransformTime()` gives the greatest server timestamp
accepted for a live replica during this session. The application selects
the displayed objects and coordinate space. Actor transforms in these
examples are parent-relative. Keep both hierarchies consistent.

Update `ProtocolVersion` on both ends when enabling this stream. By default
ordinary data uses the same reserved message ID followed by action 9, an `int64_t`
millisecond timestamp and 1 to 19 whole records in increasing ID order.
Each 60-byte record carries a network ID, 64-bit generation, continuity and ten floats in
position XYZ, rotation XYZW and scale XYZ order. The datagram length gives
the record count. Budget for the 64-datagram receive limit per session tick,
including other traffic. Batches from a single frame can arrive independently.

### Optional transform quantization

Use the four-argument overload to reduce the size of ordinary motion updates.
Choose steps in the units of the supplied transforms. The following example
uses the defaults of `TransformQuantization{}`.

```cpp
const TransformQuantization steps
{
    .PositionStep = 0.01f,
    .ScaleStep = 0.001f,
};
if (const auto error = objects.SendTransforms(server, serverTime, snapshots, steps))
{
    report(error);
}
```

The three-argument overload and reliable [resting poses](#transform-dormancy)
retain full precision. Both client `Handle` overloads decode either ordinary
format into the same sample history. Each packet carries its own steps and
can be used independently after loss or reordering. Rebuild both endpoints
and increment the application's `ProtocolVersion` before enabling compression.

| Ordinary format | Header | Record | Maximum records per packet |
| --- | ---: | ---: | ---: |
| Full precision (action 9) | 11 bytes | 60 bytes | 19 |
| Quantized (action 11) | 19 bytes | 44 bytes | 26 |

- Both steps must be finite and positive. Invalid steps return `invalid_argument`
  before consuming the frame time. Position and scale components are divided
  by their step and rounded to the nearest integer, with ties away from zero.
  Expect up to half a step of error per component plus floating-point rounding.
  A step of 0.01 in meters gives a half-step of 5 mm. A scale step of 0.001
  covers approximately -32.768 to 32.767. Choose steps that preserve small
  nonzero scales and avoid rounding them to zero.
- If any rounded component exceeds its integer range or reconstruction would
  overflow a float, the **whole pose** uses action 9. Selection and
  [budgets](#transform-budgets-and-priorities) still run once across the frame.
  Each recipient gets separate batches of the two formats with the same time.
  A mixed frame can require an extra packet. The number of records in a budget
  stays the same when switching formats.
- Action 11 adds two binary32 steps (position, scale) after the timestamp.
  The record keeps the ID, generation and continuity unchanged, followed by
  three signed 32-bit position indices, three 16-bit rotation words and three
  signed 16-bit scale indices. Each triple uses XYZ order except rotation.
- For a normalized XYZW quaternion, omit the first component of greatest
  magnitude, flipping all signs if needed to make it positive. In component
  order, store the remaining three as `round(value * sqrt(2) * 16383) + 16383`
  in the low 15 bits of each word. The high bits of the first two words hold
  the low and high bits of the omitted index. The last high bit must be zero.
  Reconstruct the missing component from unit length. Invalid steps, reserved
  codes, impossible rotations and invalid records reject the entire packet.

### Transform budgets and priorities

By default each connection receives all eligible records. After `AddConnection`,
set a limit for one peer and assign weights to objects the application wants
to update more often. Both settings take effect on the next `SendTransforms`.

```cpp
// Allow up to two full batches per call with the default 19-record format.
if (!objects.SetTransformBudget(connection, 38) ||
    !objects.SetTransformPriority(id, connection, 4))
{
    return false;
}
```

- The limit counts records per connection per call. The application controls
  the call rate. A limit of zero pauses movement and freezes wait counts.
  Pass `std::nullopt` to restore unlimited movement. Reliable lifecycle and
  field messages, time probes and other session traffic remain independent.
  The settings are server-local and keep the same packet format.
- Only relevant records supplied in this frame with a queued creation compete
  for slots. When the limit is exceeded, the server chooses the largest
  `weight * (1 + skippedFrames)`, breaking ties by higher weight and then
  smaller network ID. For two continuously submitted objects with weights
  2 and 1 sharing a single slot, the first three choices are the heavier
  object twice and then the lighter one. Use small ratios to bound the wait.
- Each eligible record deferred by the limit gains one skipped frame. Omitted
  records keep their count. A send attempt resets it even on a socket error.
  No old transform is queued. Keep submitting fresh samples, including the
  current continuity value. Budget deferral alone returns no error.
- Both setters return false for an unknown connection. Priority also requires
  a live replicated object and a positive weight. Use 1 to restore the default.
  A weight can be set before creation or while hidden. Re-entry preserves the
  weight and starts a new replica with zero skipped frames. Unregistration
  clears that object's settings and disconnect discards the peer's policy.

### Transform dormancy

When motion stops for an extended period, call `SleepTransform` once before
`Flush`. The application decides when an object rests and when it moves again.
An awake object streams as usual. Dormancy applies to its transform for all
connections. It leaves simulation, ownership, visibility, fields and removal
active.

```cpp
// On the transition to rest, capture the final pose before this tick's Flush.
const NetworkTransform stopped
{
    .Id = id,
    .Value = actor->GetTransform(),
    .Continuity = continuity,
};
if (!objects.SleepTransform(serverTime, stopped))
{
    return false;
}
```

Omit sleeping objects when assembling subsequent frames. A game that already
tracks active objects can remove the ID from its own update list. Otherwise
check `objects.IsTransformDormant(id)` before reading the pose. On the first
tick of new motion, call `objects.WakeTransform(id)` and resume submitting
fresh poses to `SendTransforms`.

- Sleep requires a live, awake replicated object and a valid pose. Use the
  same simulation clock as the stream. The timestamp must be newer than the
  registry's last nonempty frame and any previous sleep for this ID. Several
  objects may sleep at the same time. Send the remaining active objects at
  that time after `Flush`. Invalid requests return false without changing state.
- Each relevant connection gets one reliable final pose after creation,
  including on late join and re-entry. A full window defers the pose to a
  later `Flush`. This uses one reliable slot even with a zero movement budget.
  A large simultaneous stop can delay field updates. Ordinary frames still
  validate all submitted records and consume the timestamp on nonempty input,
  then skip sleeping IDs before per-peer selection. Sleep clears skipped-frame
  counts and preserves priority weights.
- Wake succeeds for any live replicated ID, including one already awake.
  It discards the retained pose and cancels any copies waiting for queue space.
  Already queued messages drain normally. Submit the first awake sample at
  a time strictly newer than the sleep. Wake sends no message of its own.
- Both client `Handle` overloads feed the final pose into `SampleTransform`.
  Playback holds it until the first newer sample, avoiding interpolation over
  the rest interval. A late final pose cannot overwrite newer movement or a
  different replica generation.
- When enabling dormancy, rebuild both endpoints and increment the application's
  `ProtocolVersion`. The reliable payload uses `kNetworkObjectMessageId`, action
  10, an `int64_t` time in milliseconds and one 60-byte transform record in
  the same layout as action 9. Ordinary batches and UDP sessions are unchanged.

### Server time and adaptive playback

Enable time probes on both peers together. Reserve `kNetworkObjectMessageId`
(65535) in **both directions** and update the application's `ProtocolVersion`.
The UDP session wire version stays unchanged. Manual sampling still works
without probes.

On the server, route events through `HandleTimeRequest` before application
dispatch. Continue processing admission, `AddConnection`, `RemoveConnection`
and other events as usual. Pass current nonnegative simulation time in
milliseconds on the same timeline as `SendTransforms`. Reply promptly,
including on ticks without movement.

```cpp
while (auto event = server.PollEvent())
{
    const auto result = objects.HandleTimeRequest(server, *event, serverTime);
    if (result == NetworkObjectResult::Ignored)
    {
        handleServerEvent(*event);
    }
    else if (result == NetworkObjectResult::Rejected)
    {
        recordDroppedProbe();
    }
}
```

`Applied` means the server sent a reply to the registered session sender.
`Rejected` includes malformed requests, unknown connections, invalid server
time and local send failure. Drop that probe. The client will try again.
Each ordinary UDP request (action 6) and response (7) carries a nonzero
32-bit sequence followed by a signed 64-bit millisecond count, zero for
requests. The client sends at most once per second, keeps one pending
request and replaces it after two seconds without a timely reply.

On the client, use one nondecreasing `steady_clock` time point per frame.
Call `client.Tick(now)`, drain **all** events through either `Handle`
overload as above, then run this while connected.

```cpp
if (const auto error = replicas.SyncTime(client, now))
{
    report(error);
}
if (const auto renderTime = replicas.RenderTime(now))
{
    for (const auto& [id, actor] : remoteActors)
    {
        if (const auto pose = replicas.SampleTransform(id, *renderTime))
        {
            actor->SetTransform(*pose);
        }
    }
}
```

- `SyncTime` timestamps the first matching reply and newest accepted frame
  from this drain. Duplicate or obsolete replies have no effect. A failed
  probe send returns its socket error. Outside a session the call returns
  `not_connected`. Disconnect and `Clear()` reset all timing and sample state.
- `EstimatedServerTime(now)` is empty until a reply has been processed by
  `SyncTime`. It advances the server's reply time by half the measured round
  trip and elapsed local time. Shorter round trips take precedence for up to
  five seconds. Corrections can move this estimate in either direction.
  Unequal path delays, polling latency, pauses and simulation speed changes
  affect accuracy. Use the estimate only for presentation or diagnostics.
- `RenderTime(now)` starts once `SyncTime` observes movement, even before a
  reply arrives. It follows the estimated server time less half the round
  trip, falling back to the latest frame plus local elapsed time when probes
  are missing or disagree by more than the buffer. The buffer starts at
  100 ms and targets twice the sum of the smoothed frame interval and
  arrival jitter, bounded to 30–250 ms. Jitter measures the difference
  between arrival spacing and server timestamp spacing. Use periodic frames.
- Playback normally adjusts speed by up to 10 percent to approach the
  target. It can skip ahead after a long gap and holds at the latest
  accepted frame during loss. It never reverses within a session.
  `SampleTransform` still clamps each object's history independently.
  The registry performs no prediction, extrapolation or Actor updates.

### Client prediction and server reconciliation

Include `"ClientPrediction.h"` from `libe.NetworkObjects`. Keep one
`ClientPrediction<Input, State>` for each locally controlled object, starting
from the server's initial state. Use its `Current()` for local presentation.
Keep sampling remote objects on the delayed `RenderTime` timeline.

For example, the application can predict one fixed step with a small input
and a complete simulation state. Include everything the next step depends
on, such as velocity as well as position.

```cpp
#include "ClientPrediction.h"

struct Input
{
    int Axis;
};

struct State
{
    float X;
    float Velocity;
};

State Simulate(State state, const Input& input)
{
    constexpr float kStep = 1.0f / 60.0f;
    state.Velocity += static_cast<float>(input.Axis) * kStep;
    state.X += state.Velocity * kStep;
    return state;
}

using Prediction = libe::ClientPrediction<Input, State>;

void Step(Prediction& prediction, Input input, auto&& present, auto&& sendBatch)
{
    if (prediction.Predict(input, Simulate))
    {
        present(prediction.Current());
    }
    sendBatch(prediction.Pending());
}

void Correct(Prediction& prediction, uint64_t serverTick, uint64_t lastProcessed,
    State authoritative, auto&& present)
{
    if (prediction.Reconcile(serverTick, lastProcessed, authoritative, Simulate))
    {
        present(prediction.Current());
    }
}
```

- Construct with `Prediction prediction(initialState)`. The optional second
  argument limits pending inputs to 128 by default. Zero throws
  `std::invalid_argument`. Use small values with nonthrowing moves.
  Simulation runs synchronously and can repeat. Keep it deterministic,
  with no sends, one-shot effects or calls back into the predictor.
- `Predict` returns a 64-bit sequence starting at 1. A full history or
  exhausted sequence space returns an empty optional without advancing.
  `Pending()` borrows the unconfirmed `Sequence` and `Value` pairs in order
  until the next update. Continue sending outstanding inputs while stalled.
- Implement `sendBatch` with application `UdpMessages`. For ordinary UDP,
  repeat a bounded prefix of the oldest pending inputs that fits a packet.
  Include the object ID and a server-issued identifier for the current
  ownership interval in both directions. Discard the predictor when that
  interval ends, the object disappears or the session closes. Reject late
  traffic from earlier intervals even if the same player regains control.
- On the server, call `objects.ResolveOwned(id, sender)` with the event
  sender. Check the interval, input ranges and simulation budget. Process
  each sequence once in order. Return the server tick, the last contiguous
  sequence settled (initially 0) and the corresponding complete state to
  that owner. Send fresh corrections periodically so a lost reply can
  recover. A transport acknowledgment alone cannot retire input.
- After validating the correction, call `Reconcile`. If the server settled
  input 1 while 1–3 were pending, the new state starts at the server result
  and runs inputs 2 and 3 again. A newer tick can update the state with the
  same acknowledgment. Duplicate or older ticks, decreasing acknowledgments
  and unissued sequences return false without changing state or history.
  Use an increasing simulation tick independent of the playback clock.

## Raw datagram loopback example

Keep the sockets alive across ticks. For a local test in one process, let the OS
choose both ports. A separate client needs the server's actual address and port.

```cpp
#include "UdpSocket.h"

using namespace libe;

UdpSocket server(Ipv4Endpoint::Loopback(0));
UdpSocket client(Ipv4Endpoint::Loopback(0));
const std::array request = {std::byte{1}, std::byte{2}};
if (const auto error = client.SendTo(server.GetLocalEndpoint(), request))
{
    throw std::system_error(error, "SendTo");
}
```

Poll from the owner's tick. Bound the number of attempts so even a queue full
of invalid packets leaves time for simulation. The example echoes local test
traffic. Use the same receive operation on the client to read the reply.

```cpp
std::error_code PollLoopback(UdpSocket& socket)
{
    std::array<std::byte, 1200> buffer;
    for (int attempt = 0; attempt < 32; ++attempt)
    {
        const auto packet = socket.ReceiveFrom(buffer);
        if (packet.Error == std::errc::operation_would_block)
        {
            break;
        }
        if (packet.Error == std::errc::message_size)
        {
            continue;
        }
        if (packet.Error)
        {
            return packet.Error;
        }

        const auto payload = std::span(buffer).first(packet.Size);
        if (const auto error = socket.SendTo(packet.Sender, payload))
        {
            return error;
        }
    }
    return {};
}
```

## Raw socket lifetime and errors

- Construction opens and binds a nonblocking IPv4 socket. Failure throws
  `std::system_error` and releases acquired resources. Destruction closes it.
  An owner can use `std::optional<UdpSocket>` and call `emplace` in `BeginPlay`
  and `reset` in `EndPlay`. Serialize access and destruction on the owning thread.
- `Ipv4Endpoint::Loopback(port)` binds to 127.0.0.1.
  `Ipv4Endpoint::Any(port)` binds all local IPv4 interfaces. Its wildcard
  address is unsuitable as a remote destination. For a specific interface
  use `Ipv4Endpoint{.Address = {192, 0, 2, 1}, .Port = 7777}` with your address.
- Each call borrows the supplied span for that call only. A successful
  receive returns one complete datagram, including a possible zero-byte
  payload. Disregard the buffer and sender on error. A truncated datagram
  is consumed with `std::errc::message_size`.
- Send success means the local socket accepted the datagram. Payloads above
  65,507 bytes return `std::errc::message_size`. The network can impose a lower
  limit. Either operation can return `std::errc::operation_would_block`.
  Other failures are reported as error codes. There is no internal retry queue.
- UDP offers no delivery or ordering guarantee. A source address does not
  establish player identity.
