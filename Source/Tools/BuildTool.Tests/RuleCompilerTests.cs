using System.Runtime.Loader;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class RuleCompilerTests
{
    [Fact]
    public async Task ConcurrentAndRepeatedCompilationsUseIsolatedCollectibleContexts()
    {
        using var first = new GenerationFixture();
        using var second = new GenerationFixture();
        var firstSource = first.Module("Entry", "PrivateDefinitions = [\"FIRST\"],");
        var secondSource = second.Module("Entry", "PrivateDefinitions = [\"SECOND\"],");
        var compilations = await Task.WhenAll(
            RuleCompiler.LoadAsync([firstSource]),
            RuleCompiler.LoadAsync([secondSource]));
        using var firstAssembly = compilations[0];
        using var secondAssembly = compilations[1];

        Assert.Equal("FIRST", Assert.Single(Evaluate(firstAssembly, first).PrivateDefinitions));
        Assert.Equal("SECOND", Assert.Single(Evaluate(secondAssembly, second).PrivateDefinitions));
        var firstContext = AssemblyLoadContext.GetLoadContext(firstAssembly.Rules[0].Type.Assembly)!;
        var secondContext = AssemblyLoadContext.GetLoadContext(secondAssembly.Rules[0].Type.Assembly)!;
        Assert.True(firstContext.IsCollectible);
        Assert.True(secondContext.IsCollectible);
        Assert.NotSame(firstContext, secondContext);

        File.WriteAllText(firstSource, File.ReadAllText(firstSource).Replace("FIRST", "UPDATED"));
        using var updated = await RuleCompiler.LoadAsync([firstSource]);
        Assert.Equal("UPDATED", Assert.Single(Evaluate(updated, first).PrivateDefinitions));
        Assert.Equal("FIRST", Assert.Single(Evaluate(firstAssembly, first).PrivateDefinitions));
    }

    [Fact]
    public async Task HostFrameworkReferencesAndImplicitUsingsRemainAvailable()
    {
        using var fixture = new GenerationFixture();
        var source = fixture.Module("Entry", """
            PrivateDefinitions = [Path.GetFileName(context.ModuleDirectory), typeof(List<int>).Name, typeof(HttpClient).Name],
            """);
        File.AppendAllText(source, """

            #if !NET11_0 || !NET8_0_OR_GREATER || DEBUG
            #error Rules must use the .NET 11 host framework and Release compilation symbols.
            #endif
            """);
        using var compiled = await RuleCompiler.LoadAsync([source]);
        Assert.Equal(["Entry", "List`1", "HttpClient"], Evaluate(compiled, fixture).PrivateDefinitions.ToArray());
    }

    [Fact]
    public async Task DiagnosticsIncludeRuleFileLineAndCompilerErrorCode()
    {
        using var fixture = new GenerationFixture();
        var source = fixture.Module("Entry", "PrivateDefinitions = [DoesNotExist],");
        var error = await Assert.ThrowsAsync<InvalidOperationException>(() => RuleCompiler.LoadAsync([source]));
        Assert.Contains(source + "(", error.Message);
        Assert.Contains("error CS", error.Message);
        Assert.Contains("DoesNotExist", error.Message);
    }

    [Fact]
    public async Task CancellationIsObservedBeforeReadingSources()
    {
        using var fixture = new GenerationFixture();
        using var cancellation = new CancellationTokenSource();
        cancellation.Cancel();
        await Assert.ThrowsAnyAsync<OperationCanceledException>(() =>
            RuleCompiler.LoadAsync([Path.Combine(fixture.Root, "Missing.Module.cs")], cancellation.Token));
    }

    private static ModuleDefinition Evaluate(CompiledRuleAssembly assembly, GenerationFixture fixture)
    {
        var compiled = Assert.Single(assembly.Rules);
        var instance = (ModuleRules)Activator.CreateInstance(compiled.Type)!;
        return instance.Evaluate(new(fixture.Root, Path.GetDirectoryName(compiled.FilePath)!,
            "Test", "Windows", "x64", BuildConfiguration.Debug));
    }
}
