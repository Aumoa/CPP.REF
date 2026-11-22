using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.Loader;
using BuildTool.Execution;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using BuildTool.Installations;
using Xunit;

namespace BuildTool.Tests;

public sealed class ObjectBindingTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate nint GetApi();

    private sealed class ScriptContext(string directory) : AssemblyLoadContext(isCollectible: true)
    {
        protected override Assembly? Load(AssemblyName name)
        {
            var path = Path.Combine(directory, name.Name + ".dll");
            if (!File.Exists(path))
            {
                return null;
            }
            using var stream = File.OpenRead(path);
            return LoadFromStream(stream);
        }
    }

    [Theory]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    public async Task GeneratedConstructorsCreateAndReleaseRealNativeObjects(BuildConfiguration name)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Base", "GenerateReflection = true, PublicDependencies = [\"libe.CoreObject\"],");
        var baseDirectory = Path.Combine(fixture.Root, "Source", "Runtime", "Base");
        File.WriteAllText(Path.Combine(baseDirectory, "Public", "Base.h"), """
            #pragma once
            #include "Object.h"
            #include "ReflectionMacros.h"
            #include "Base.generated.h"

            namespace bindings::test
            {
                LIBECLASS()
                class Base : public libe::Object
                {
                    LIBEGBODY()

                public:
                    Base();
                    virtual ~Base() noexcept override;
                };
            }
            """);
        File.WriteAllText(Path.Combine(baseDirectory, "Private", "Base.cpp"), """
            #include "Base.h"
            #include "ObjectBinding.h"
            #include <thread>

            namespace
            {
                int s_created = 0;
                int s_destroyed = 0;
                int s_wrongThread = 0;
                std::thread::id s_owner;
            }
            bindings::test::Base::Base()
            {
                if (s_created == 0)
                {
                    s_owner = std::this_thread::get_id();
                }
                ++s_created;
            }
            bindings::test::Base::~Base() noexcept
            {
                ++s_destroyed;
                if (s_owner != std::this_thread::get_id())
                {
                    ++s_wrongThread;
                }
            }
            extern "C" LIBE_BINDING_EXPORT int ProbeStats(int index) noexcept
            {
                if (index == 0)
                {
                    return s_created;
                }
                if (index == 1)
                {
                    return s_destroyed;
                }
                return s_wrongThread;
            }
            """);
        fixture.Module("Entry", "GenerateReflection = true, PublicDependencies = [\"test.Base\"],");
        var entryDirectory = Path.Combine(fixture.Root, "Source", "Runtime", "Entry");
        File.WriteAllText(Path.Combine(entryDirectory, "Private", "Entry.cpp"), "#include \"Bindings.h\"\n");
        File.WriteAllText(Path.Combine(entryDirectory, "Private", "Bindings.h"), """
            #pragma once
            #include "Base.h"
            #include <stdexcept>
            #include "Bindings.generated.h"

            namespace bindings::test
            {
                LIBECLASS()
                class Derived final : public Base
                {
                    LIBEGBODY()
                };

                LIBECLASS()
                class Throwing final : public Base
                {
                    LIBEGBODY()

                public:
                    Throwing()
                    {
                        throw std::runtime_error("native constructor failure");
                    }
                };

                LIBECLASS()
                class Abstract : public Base
                {
                    LIBEGBODY()

                public:
                    virtual void Method() = 0;
                };
            }
            """);
        Directory.CreateDirectory(Path.Combine(entryDirectory, "Scripts"));
        File.WriteAllText(Path.Combine(entryDirectory, "Scripts", "Probe.cs"), ManagedProbe);
        var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
        (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, "x64");
        var configuration = project.Configurations.Single(value => value.Name == name);
        var modules = configuration.Modules.Values.ToArray();
        var generated = await NativeCompilation.GenerateReflectionAsync(project, name, modules, CancellationToken.None);
        var factoryPath = Path.Combine(fixture.Root, "Artifacts", "Generated", "Bindings", "Test", platform, "x64",
            name.ToString(), "Native", "test.Entry", "ObjectFactories.gen.cpp");
        var factoryTime = File.GetLastWriteTimeUtc(factoryPath);
        await NativeCompilation.GenerateReflectionAsync(project, name, modules, CancellationToken.None);
        Assert.Equal(factoryTime, File.GetLastWriteTimeUtc(factoryPath));
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var outputDirectory = Path.Combine(fixture.Root, "Artifacts", "Tests", "ObjectBindings", name.ToString());
        var compilation = NativeCompilation.Create(project, configuration, modules, installation, outputDirectory, generated);
        // The shared library is a test host only; production modules remain static archives.
        await Parallel.ForEachAsync(compilation, new ParallelOptions
        {
            MaxDegreeOfParallelism = 4,
        }, async (action, token) =>
        {
            Directory.CreateDirectory(Path.GetDirectoryName(action.Output)!);
            var command = platform == "Windows" ? action.Command : action.Command with
            {
                Arguments = [.. action.Command.Arguments, "-fPIC"],
            };
            await command.RunAsync(token);
        });
        var binary = Path.Combine(outputDirectory, platform == "Windows" ? "Bindings.dll" : "libBindings.so");
        var link = installation.Link(fixture.Root, binary, compilation.Select(action => action.Output).ToArray(), [], [], [],
            TargetOutputKind.Executable, name);
        link = link with
        {
            Arguments = [.. link.Arguments, platform == "Windows" ? "/DLL" : "-shared"],
        };
        await link.RunAsync(CancellationToken.None);
        var actions = await ManagedBuilder.PlanAsync(project, configuration, modules, CancellationToken.None);
        await NativeActionScheduler.ExecuteAsync(actions.Select(action => new NativeBuildAction(action.Output, action.Inputs,
            async token =>
            {
                await ManagedBuilder.ExecuteAsync(action, token);
            })).ToArray(), 2, CancellationToken.None);

        var library = NativeLibrary.Load(binary);
        var context = new ScriptContext(ManagedPaths.OutputDirectory(project, name.ToString()));
        try
        {
            var api = Marshal.GetDelegateForFunctionPointer<GetApi>(NativeLibrary.GetExport(library, "LibeGetObjectBindingApi"))();
            var stats = NativeLibrary.GetExport(library, "ProbeStats");
            using var scriptStream = File.OpenRead(Path.Combine(ManagedPaths.OutputDirectory(project, name.ToString()), "test.Entry.dll"));
            var script = context.LoadFromStream(scriptStream);
            script.GetType("BindingsFixture.Probe", throwOnError: true)!.GetMethod("Run")!.Invoke(null, [api, stats]);
        }
        finally
        {
            context.Unload();
            NativeLibrary.Free(library);
        }
        File.WriteAllText(Path.Combine(entryDirectory, "Private", "Bindings.h"), "#pragma once\n");
        File.Delete(Path.Combine(entryDirectory, "Scripts", "Probe.cs"));
        project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, "x64");
        configuration = project.Configurations.Single(value => value.Name == name);
        generated = await NativeCompilation.GenerateReflectionAsync(project, name, configuration.Modules.Values.ToArray(), CancellationToken.None);
        Assert.False(File.Exists(factoryPath));
        Assert.DoesNotContain(factoryPath, generated.GetValueOrDefault("test.Entry", []));
    }

    private const string ManagedProbe = """
        using System.Runtime.CompilerServices;
        using Bindings.Test;
        using libe;

        namespace BindingsFixture;

        public static unsafe class Probe
        {
            private static void Require(bool value, string message)
            {
                if (!value)
                {
                    throw new InvalidOperationException(message);
                }
            }

            [MethodImpl(MethodImplOptions.NoInlining)]
            private static WeakReference Abandon()
            {
                return new WeakReference(new Derived());
            }

            public static void Run(nint api, nint statsAddress)
            {
                var stats = (delegate* unmanaged[Cdecl]<int, int>)statsAddress;
                var rejected = false;
                try
                {
                    _ = new Derived();
                }
                catch (InvalidOperationException)
                {
                    rejected = true;
                }
                Require(rejected, "A constructor must reject an uninitialized runtime.");

                uint* badApi = stackalloc uint[2];
                badApi[0] = 8;
                badApi[1] = 99;
                try
                {
                    NativeObjectRuntime.Initialize((nint)badApi);
                    throw new InvalidOperationException("An incompatible ABI was accepted.");
                }
                catch (NotSupportedException)
                {
                }

                using var runtime = NativeObjectRuntime.Initialize(api);
                var first = new Derived();
                Base alias = first;
                Require(first.IsAlive && ReferenceEquals(first, alias), "The wrapper must represent one native instance.");
                Require(stats(0) == 1 && stats(1) == 0, "An inheritance chain must construct the most-derived native type once.");
                first.Dispose();
                Require(!first.IsAlive && stats(1) == 1, "Owner-thread Dispose must release the native strong reference.");
                Require(!Object.Destroy(first), "Destroy of a released wrapper must be harmless.");

                using var second = new Derived();
                Require(Object.Destroy(second) && !Object.Destroy(second), "Forced Destroy must happen once.");
                Require(!second.IsAlive && stats(1) == 2, "Forced Destroy must invalidate the wrapper immediately.");

                var foreign = new Derived();
                var releaseThread = new Thread(() => foreign.Dispose());
                releaseThread.Start();
                releaseThread.Join();
                Require(stats(1) == 2, "A foreign release must not run the native destructor.");
                foreign.Dispose();
                Require(stats(1) == 2, "Repeated Dispose must not release the same native lease twice.");
                runtime.Collect();
                Require(stats(1) == 3, "Collection must drain releases on the owner thread.");

                var weak = Abandon();
                GC.Collect();
                GC.WaitForPendingFinalizers();
                GC.Collect();
                Require(!weak.IsAlive, "The runtime must not root abandoned wrappers.");
                Require(stats(1) == 3, "A finalizer must queue rather than perform native destruction.");
                runtime.Collect();
                Require(stats(1) == 4, "A queued GC release must be drained.");

                try
                {
                    _ = new Throwing();
                    throw new InvalidOperationException("The throwing native constructor unexpectedly returned.");
                }
                catch (NativeException error)
                {
                    Require(error.Message == "native constructor failure", "Native constructor exceptions must cross as owned failures.");
                }
                Require(stats(0) == 5 && stats(1) == 5, "A failed constructor must unwind the native base.");
                try
                {
                    _ = new Abstract();
                    throw new InvalidOperationException("An abstract native class was constructed.");
                }
                catch (NativeException error)
                {
                    Require(error.Message.Contains("parameterless constructor"), "Unsupported constructors must produce a clear failure.");
                }

                var held = new Derived();
                var foreignRejected = false;
                var accessThread = new Thread(() =>
                {
                    try
                    {
                        _ = held.IsAlive;
                    }
                    catch (InvalidOperationException)
                    {
                        foreignRejected = true;
                    }
                });
                accessThread.Start();
                accessThread.Join();
                Require(foreignRejected, "Wrong-thread access must be rejected before native access.");
                runtime.Dispose();
                Require(!held.IsAlive && stats(1) == 6, "Shutdown must release outstanding wrapper references.");
                using (var restarted = NativeObjectRuntime.Initialize(api))
                {
                    using var next = new Derived();
                    Require(next.IsAlive && !held.IsAlive, "An old wrapper must not revive in a new session.");
                }
                held.Dispose();
                Require(stats(0) == 7 && stats(1) == 7 && stats(2) == 0, "All native instances must be destroyed once on the owner thread.");
            }
        }
        """;
}
