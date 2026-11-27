using System.Text;

namespace HeaderTool;

public static class NativeVirtualGenerator
{
    public static IEnumerable<NativeVirtualSlot> Slots(ManagedClassDefinition type) => type.VirtualSlots.IsEmpty
        ? type.Functions.Select(function => new NativeVirtualSlot(type.NativeName, function))
        : type.VirtualSlots;

    public static bool HasProxy(ManagedClassDefinition type) => !type.IsSealed && Slots(type).Any(slot => CanOverride(slot.Function));
    public static bool CanOverride(ReflectedFunction function) => function.IsVirtual && !function.IsFinal &&
        !function.IsNoexcept && function.PropertyName is null && function.ReturnConversion is null &&
        function.ReturnObject is null && function.Parameters.All(parameter => parameter.Conversion is null && parameter.ObjectConversion is null);

    public static string ProxyName(ManagedClassDefinition type) => "LibeProxy_" +
        Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(Encoding.UTF8.GetBytes(type.NativeName))).ToLowerInvariant();

    public static string GenerateNative(ManagedClassDefinition type)
    {
        var result = new StringBuilder();
        if (!HasProxy(type))
        {
            return "";
        }
        result.Append("    class ").Append(ProxyName(type)).Append(" final : public ::").Append(type.NativeName)
            .Append(", public NativeManagedPeer\n    {\n    public:\n");
        foreach (var slot in Slots(type).Where(slot => CanOverride(slot.Function)))
        {
            var function = slot.Function;
            result.Append("        virtual ").Append(function.ReturnType).Append(' ').Append(function.Name).Append('(')
                .Append(string.Join(", ", function.Parameters.Select((parameter, index) => parameter.Type + " arg" + index)))
                .Append(')').Append(function.IsConst ? " const" : "").Append(" override\n        {\n")
                .Append("            if (!HasManagedPeer())\n            {\n");
            if (function.IsPureVirtual)
            {
                result.Append("                throw std::runtime_error(\"The managed implementation is unavailable.\");\n");
            }
            else
            {
                result.Append("                return ::").Append(type.NativeName).Append("::").Append(function.Name).Append('(')
                    .Append(string.Join(", ", function.Parameters.Select((_, index) => "arg" + index))).Append(");\n");
            }
            result.Append("            }\n            const std::array<uint32_t, ").Append(function.Parameters.Length).Append("> arguments\n            {\n");
            for (var index = 0; index < function.Parameters.Length; index++)
            {
                result.Append("                ").Append(function.Parameters[index].Type == "bool" ? $"arg{index} ? 1u : 0u" : $"std::bit_cast<uint32_t>(arg{index})").Append(",\n");
            }
            result.Append("            };\n            std::array<uint32_t, ").Append(function.ReturnType == "void" ? 0 : 1)
                .Append("> output\n            {\n            };\n            InvokeManaged(u\"").Append(function.GetBindingName(slot.DeclaringType))
                .Append("\", arguments, output);\n");
            if (function.ReturnType != "void")
            {
                result.Append("            return ").Append(function.ReturnType == "bool" ? "output[0] != 0" : $"std::bit_cast<{function.ReturnType}>(output[0])").Append(";\n");
            }
            result.Append("        }\n");
        }
        result.Append("        virtual bool InvokeNativeBase(std::u16string_view method, [[maybe_unused]] const uint32_t* arguments, [[maybe_unused]] uint32_t* output) override\n        {\n");
        foreach (var slot in Slots(type).Where(slot => slot.Function.PropertyName is null &&
            slot.Function.ReturnConversion is null && slot.Function.ReturnObject is null &&
            slot.Function.Parameters.All(parameter => parameter.Conversion is null && parameter.ObjectConversion is null)))
        {
            var function = slot.Function;
            foreach (var binding in slot.BaseBindings.Append(new(type.NativeName, function.GetBindingName(slot.DeclaringType), function.IsPureVirtual)))
            {
                result.Append("            if (method == u\"").Append(binding.BindingName).Append("\")\n            {\n");
                if (binding.IsPureVirtual)
                {
                    result.Append("                throw std::logic_error(\"A pure virtual function has no native base implementation.\");\n");
                }
                else
                {
                    result.Append("                ").Append(function.ReturnType == "void" ? "" : "const auto value = ")
                        .Append("::").Append(binding.NativeType).Append("::").Append(function.Name).Append('(')
                        .Append(string.Join(", ", function.Parameters.Select((parameter, index) => parameter.Type == "bool"
                            ? $"arguments[{index}] != 0" : $"std::bit_cast<{parameter.Type}>(arguments[{index}])")))
                        .Append(");\n");
                    if (function.ReturnType != "void")
                    {
                        result.Append("                output[0] = ")
                            .Append(function.ReturnType == "bool" ? "value ? 1u : 0u" : "std::bit_cast<uint32_t>(value)").Append(";\n");
                    }
                    result.Append("                return true;\n");
                }
                result.Append("            }\n");
            }
        }
        return result.Append("            return false;\n        }\n    };\n\n").ToString();
    }

    public static void AppendManaged(StringBuilder result, ManagedClassDefinition type, string indent)
    {
        if (!type.Functions.Any(CanOverride))
        {
            return;
        }
        result.Append('\n').Append(indent).Append("    protected override bool TryInvokeNativeVirtual(string method, global::System.ReadOnlySpan<uint> arguments, global::System.Span<uint> result)\n")
            .Append(indent).Append("    {\n");
        foreach (var function in type.Functions.Where(CanOverride))
        {
            result.Append(indent).Append("        if (method == \"").Append(function.GetBindingName(type.NativeName)).Append("\")\n")
                .Append(indent).Append("        {\n").Append(indent).Append("            ")
                .Append(function.ReturnType == "void" ? "" : "var value = ").Append('@').Append(function.Name).Append('(')
                .Append(string.Join(", ", function.Parameters.Select((parameter, index) => parameter.Type switch
                {
                    "int" => $"unchecked((int)arguments[{index}])",
                    "float" => $"global::System.BitConverter.UInt32BitsToSingle(arguments[{index}])",
                    _ => $"arguments[{index}] != 0",
                }))).Append(");\n");
            if (function.ReturnType != "void")
            {
                result.Append(indent).Append("            result[0] = ").Append(function.ReturnType switch
                {
                    "int" => "unchecked((uint)value)",
                    "float" => "global::System.BitConverter.SingleToUInt32Bits(value)",
                    _ => "value ? 1u : 0u",
                }).Append(";\n");
            }
            result.Append(indent).Append("            return true;\n").Append(indent).Append("        }\n");
        }
        result.Append(indent).Append("        return base.TryInvokeNativeVirtual(method, arguments, result);\n")
            .Append(indent).Append("    }\n");
    }
}
