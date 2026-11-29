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
// Type identity is sufficient for class generation; optional converters describe an explicit value boundary.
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

    // Object mappings support the protected Object(string nativeType) construction chain.
    public bool IsObject
    {
        get;
        init;
    }

    public required string NativeHeader
    {
        get;
        init;
    }

    // Exact shared wire size; required when a value conversion is used by a function.
    public int BoundarySize
    {
        get;
        init;
    }

    public string? NativeBoundaryType
    {
        get;
        init;
    }

    public string? ManagedBoundaryType
    {
        get;
        init;
    }

    public string? NativeToBoundary
    {
        get;
        init;
    }

    public string? NativeFromBoundary
    {
        get;
        init;
    }

    public string? ManagedToBoundary
    {
        get;
        init;
    }

    public string? ManagedFromBoundary
    {
        get;
        init;
    }

    // Converter returns an IDisposable scope with an unmanaged Value for synchronous inputs.
    public bool ManagedScopedArgument
    {
        get;
        init;
    }

    public BindingOwnership Ownership
    {
        get;
        init;
    }

    public BindingValueForms Forms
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
