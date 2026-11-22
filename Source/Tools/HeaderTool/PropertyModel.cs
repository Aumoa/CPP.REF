using System.Security.Cryptography;
using System.Text;

namespace HeaderTool;

public sealed record ManagedProperty(string Name, string Type, string Access,
    ReflectedFunction? Getter, ReflectedFunction? Setter);

public static class PropertyModel
{
    public static string AccessType(string nativeName) =>
        "PropertyAccess_" + Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(nativeName)))[..24];

    public static string HelperName(ReflectedFunction function) => "InvokeProperty" +
        (function.Name.StartsWith("Set", StringComparison.Ordinal) ? "Set_" : "Get_") + function.PropertyName;

    public static ManagedProperty[] Create(ManagedClassDefinition type)
    {
        var result = new List<ManagedProperty>();
        foreach (var group in type.Functions.Where(function => function.PropertyName is not null)
            .GroupBy(function => function.PropertyName!, StringComparer.Ordinal).OrderBy(group => group.Key, StringComparer.Ordinal))
        {
            void Error(ReflectedFunction function, string message) => throw new InvalidOperationException(
                $"{type.Source}:{function.Line}: Property {type.NativeName}::{group.Key}: {message}");
            ReflectedFunction? getter = null;
            ReflectedFunction? setter = null;
            foreach (var function in group)
            {
                if (function.Name.StartsWith("Set", StringComparison.Ordinal) && function.Name.Length > 3 &&
                    function.ReturnType == "void" && function.Parameters.Length == 1)
                {
                    if (setter is not null)
                    {
                        Error(function, "Multiple setters cannot be represented by one C# property.");
                    }
                    setter = function;
                }
                else if (((function.Name.StartsWith("Get", StringComparison.Ordinal) && function.Name.Length > 3) ||
                    (function.Name.StartsWith("Is", StringComparison.Ordinal) && function.Name.Length > 2 && GetterType(function) == "bool")) &&
                    function.ReturnType != "void" && function.Parameters.IsEmpty)
                {
                    if (getter is not null)
                    {
                        Error(function, "Multiple getters (including Is/Get) are ambiguous.");
                    }
                    getter = function;
                }
                else
                {
                    Error(function, "Expected Is*()/Get*() getter or void Set*(value) setter; Is* must return bool.");
                }
            }
            var first = getter ?? setter!;
            if (group.Key == type.ManagedName.Split('.')[^1] || group.Key is "Dispose" or "GetType" or "IsAlive" or "InvokeNativeFunction" or "RetainNativeObject" or "ReceiveNativeObject" ||
                type.Functions.Any(function => function.PropertyName is null && function.Name == group.Key))
            {
                Error(first, "The property name conflicts with a generated member or Object API.");
            }
            static string Normalize(string name) => name.Replace("global::", "") switch
            {
                "System.Int32" => "int",
                "System.Single" => "float",
                "System.Boolean" => "bool",
                var value => value,
            };
            static string GetterType(ReflectedFunction function) => Normalize(function.ReturnObject?.ManagedSpelling ?? function.ReturnConversion?.ManagedType ?? function.ReturnType);
            static string SetterType(ReflectedFunction function) => Normalize(function.Parameters[0].ObjectConversion?.ManagedSpelling ?? function.Parameters[0].Conversion?.ManagedType ?? function.Parameters[0].Type);
            if (getter is not null && setter is not null && GetterType(getter) != SetterType(setter))
            {
                Error(setter, "Getter and setter managed types must match.");
            }
            var access = getter is null ? setter!.Access : setter is null ? getter.Access :
                Rank(getter.Access) >= Rank(setter.Access) ? getter.Access : setter.Access;
            result.Add(new(group.Key, getter is not null ? GetterType(getter) : SetterType(setter!), access, getter, setter));
        }
        return result.ToArray();
    }

    private static int Rank(string access) => access switch
    {
        "public" => 2,
        "protected" => 1,
        _ => 0,
    };
}
