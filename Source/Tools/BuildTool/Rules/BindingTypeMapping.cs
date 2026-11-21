using System.Collections.Immutable;

namespace BuildTool.Rules;

[Flags]
public enum BindingValueForms
{
    Value = 1,
    ReadOnlyReference = 2,
    MutableReference = 4,
    ReturnValue = 8,
}

public enum BindingOwnership
{
    Value,
    Borrowed,
    Retained,
}

// Describes a manual bridge. Converter names refer to authored code, never executable Rules delegates.
// Stage 1 validates declarations and providers; HeaderTool will consume them when member bindings exist.
public sealed record BindingTypeMapping
{
    public required string NativeType
    {
        get;
        init;
    }

    public required string ManagedType
    {
        get;
        init;
    }

    public required string ProviderModule
    {
        get;
        init;
    }

    public required string NativeHeader
    {
        get;
        init;
    }

    public required string NativeBoundaryType
    {
        get;
        init;
    }

    public required string ManagedBoundaryType
    {
        get;
        init;
    }

    public required string NativeToBoundary
    {
        get;
        init;
    }

    public required string NativeFromBoundary
    {
        get;
        init;
    }

    public required string ManagedToBoundary
    {
        get;
        init;
    }

    public required string ManagedFromBoundary
    {
        get;
        init;
    }

    public required BindingOwnership Ownership
    {
        get;
        init;
    }

    public required BindingValueForms Forms
    {
        get;
        init;
    }

    public string? NativeCleanup
    {
        get;
        init;
    }

    public string? ManagedCleanup
    {
        get;
        init;
    }

    public ImmutableArray<string> InputFiles
    {
        get;
        init;
    } = [];
}
