using System.Collections.Immutable;
using System.Runtime.Loader;

namespace BuildTool.ProjectModel;

internal sealed class CompiledRuleAssembly(
    AssemblyLoadContext context, ImmutableArray<CompiledModuleRule> rules) : IDisposable
{
    private AssemblyLoadContext? loadContext = context;

    public ImmutableArray<CompiledModuleRule> Rules
    {
        get;
    } = rules;

    public void Dispose()
    {
        // Request unloading after evaluation releases the rule instances and reflection metadata.
        Interlocked.Exchange(ref loadContext, null)?.Unload();
    }
}
