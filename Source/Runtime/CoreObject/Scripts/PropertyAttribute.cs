namespace libe;

/// <summary>Marks authored C# state for Component inspection or Script Actor scene persistence.</summary>
[AttributeUsage(AttributeTargets.Field | AttributeTargets.Property, Inherited = false)]
public sealed class PropertyAttribute : Attribute
{
}
