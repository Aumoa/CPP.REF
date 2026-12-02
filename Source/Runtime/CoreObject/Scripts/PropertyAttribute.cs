namespace libe;

/// <summary>Exposes an authored C# instance field or property in the component Inspector.</summary>
[AttributeUsage(AttributeTargets.Field | AttributeTargets.Property, Inherited = false)]
public sealed class PropertyAttribute : Attribute
{
}
