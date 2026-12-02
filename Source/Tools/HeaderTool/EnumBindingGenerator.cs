using System.Collections.Immutable;
using System.Globalization;
using System.Numerics;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

namespace HeaderTool;

public sealed record ReflectedEnumerator(string Name, string Value);

public sealed record ReflectedEnum(string UnderlyingType, string ManagedKeyword, string ManagedScalar,
    int Size, bool IsSigned, ImmutableArray<ReflectedEnumerator> Values);

public sealed record ManagedEnumDefinition(ReflectedType Type, string ManagedName, string NativeHeader,
    ValueConversion Conversion);

public static partial class MetadataGenerator
{
    private static ReflectedType ParseEnum(ImmutableArray<CppToken> tokens, int annotation, int start,
        string path, ImmutableArray<string> scopes)
    {
        var line = tokens[annotation].Line;
        if (start + 3 >= tokens.Length || tokens[start].Text != "enum" ||
            tokens[start + 1].Text is not ("class" or "struct") || !IsIdentifier(tokens[start + 2].Text))
        {
            throw Error(path, line, "LIBEENUM must annotate a scoped enum definition.");
        }

        var name = tokens[start + 2].Text;
        var body = start + 3;
        var underlying = "int";
        if (tokens[body].Text == ":")
        {
            var typeStart = ++body;
            while (body < tokens.Length && tokens[body].Text is not ("{" or ";"))
            {
                body++;
            }
            underlying = string.Concat(tokens[typeStart..body].Select(token => token.Text)).TrimStart(':');
        }

        var (keyword, scalar, size, signed) = underlying.Replace("std::", "", StringComparison.Ordinal) switch
        {
            "int8_t" => ("sbyte", "SByte", 1, true),
            "uint8_t" => ("byte", "Byte", 1, false),
            "int16_t" => ("short", "Int16", 2, true),
            "uint16_t" => ("ushort", "UInt16", 2, false),
            "int" or "int32_t" => ("int", "Int32", 4, true),
            "uint32_t" => ("uint", "UInt32", 4, false),
            "int64_t" => ("long", "Int64", 8, true),
            "uint64_t" => ("ulong", "UInt64", 8, false),
            _ => ("", "", 0, false),
        };
        if (size == 0 || body >= tokens.Length || tokens[body].Text != "{")
        {
            throw Error(path, line, "LIBEENUM requires a definition with int or a fixed-width integer underlying type.");
        }

        var end = FindMatchingBrace(tokens, body, path);
        var values = ImmutableArray.CreateBuilder<ReflectedEnumerator>();
        var previous = new Dictionary<string, BigInteger>(StringComparer.Ordinal);
        var limit = BigInteger.One << (size * 8 - (signed ? 1 : 0));
        var next = BigInteger.Zero;
        for (var index = body + 1; index < end;)
        {
            var member = tokens[index++];
            if (!IsIdentifier(member.Text))
            {
                throw Error(path, member.Line, "Expected an enumerator name.");
            }
            if (index < end && tokens[index].Text == "=")
            {
                var initializer = ++index;
                while (index < end && tokens[index].Text != ",")
                {
                    index++;
                }
                var expression = tokens[initializer..index];
                if (expression.Length == 1 && previous.TryGetValue(expression[0].Text, out var alias))
                {
                    next = alias;
                }
                else if (!TryParseEnumInteger(expression, out next))
                {
                    throw Error(path, member.Line, "LIBEENUM initializers must be integer literals or aliases of earlier enumerators.");
                }
            }
            if (next < (signed ? -limit : BigInteger.Zero) || next >= limit || !previous.TryAdd(member.Text, next))
            {
                throw Error(path, member.Line, $"Enumerator '{member.Text}' must be unique and fit in {underlying}.");
            }
            values.Add(new(member.Text, next.ToString(CultureInfo.InvariantCulture)));
            next++;
            if (index < end && tokens[index++].Text != ",")
            {
                throw Error(path, member.Line, "Expected a comma after the enumerator.");
            }
        }
        return new(name, string.Join("::", scopes.Append(name)), null, path, line)
        {
            Enum = new(underlying, keyword, "System." + scalar, size, signed, values.ToImmutable()),
        };
    }

    private static bool TryParseEnumInteger(ImmutableArray<CppToken> expression, out BigInteger value)
    {
        value = BigInteger.Zero;
        if (expression.Length is < 1 or > 2 ||
            (expression.Length == 2 && expression[0].Text is not ("+" or "-")))
        {
            return false;
        }
        var literal = expression[^1].Text.Replace("'", "", StringComparison.Ordinal);
        var match = EnumIntegerPattern().Match(literal);
        if (!match.Success)
        {
            return false;
        }
        var digits = match.Groups[1].Value;
        var (radix, prefix) = digits.StartsWith("0x", StringComparison.OrdinalIgnoreCase) ? (16, 2) :
            digits.StartsWith("0b", StringComparison.OrdinalIgnoreCase) ? (2, 2) : digits[0] == '0' ? (8, 0) : (10, 0);
        foreach (var digit in digits.AsSpan(prefix))
        {
            value = value * radix + (char.IsAsciiDigit(digit) ? digit - '0' : char.ToLowerInvariant(digit) - 'a' + 10);
        }
        if (expression[0].Text == "-")
        {
            value = -value;
        }
        return true;
    }

    [GeneratedRegex(@"^(0[xX][0-9a-fA-F]+|0[bB][01]+|0[0-7]*|[1-9][0-9]*)([uU](ll|LL|[lL])?|(ll|LL|[lL])[uU]?)?$")]
    private static partial Regex EnumIntegerPattern();
}

public static class EnumBindingGenerator
{
    public static string AccessName(string nativeName) => "LibeEnum_" +
        Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(nativeName)))[..24];

    internal static void AppendNativeMetadata(StringBuilder output, ReflectedType type, string assemblyFunction)
    {
        var info = type.Enum!;
        var qualified = type.QualifiedName;
        var native = "::" + qualified;
        var underlying = "std::underlying_type_t<" + native + ">";
        output.Append("        static_assert(sizeof(").Append(underlying).Append(") == ").Append(info.Size)
            .Append(" && std::is_signed_v<").Append(underlying).Append("> == ")
            .Append(info.IsSigned ? "true" : "false").Append(");\n");
        foreach (var member in info.Values)
        {
            var bits = BigInteger.Parse(member.Value, CultureInfo.InvariantCulture) & ulong.MaxValue;
            output.Append("        static_assert(static_cast<std::uint64_t>(").Append(native).Append("::").Append(member.Name)
                .Append(") == ").Append(bits.ToString(CultureInfo.InvariantCulture)).Append("ULL);\n");
        }
        var namespaceName = qualified == type.Name ? "" : qualified[..^(type.Name.Length + 2)];
        output.Append("        static const Type ").Append(AccessName(qualified)).Append("(String(u\"").Append(namespaceName)
            .Append("\"), String(u\"").Append(type.Name).Append("\"), String(u\"").Append(qualified)
            .Append("\"), &").Append(assemblyFunction).Append(", nullptr, nullptr, false, true);\n");
    }

    public static string GenerateNative(ManagedEnumDefinition definition)
    {
        var name = definition.Type.QualifiedName;
        var access = AccessName(name);
        return $$"""
            // <auto-generated/>
            #pragma once
            #include <type_traits>
            #include "{{definition.NativeHeader}}"

            namespace libe::bindings::generated
            {
                struct {{access}}
                {
                    using Wire = std::underlying_type_t<::{{name}}>;

                    static Wire ToBoundary(::{{name}} value) noexcept
                    {
                        return static_cast<Wire>(value);
                    }

                    static ::{{name}} FromBoundary(Wire value) noexcept
                    {
                        return static_cast<::{{name}}>(value);
                    }
                };
            }
            """;
    }

    public static string GenerateManaged(IEnumerable<ManagedEnumDefinition> definitions)
    {
        var output = new StringBuilder();
        foreach (var definition in definitions.OrderBy(item => item.ManagedName, StringComparer.Ordinal))
        {
            var type = definition.Type.Enum!;
            var separator = definition.ManagedName.LastIndexOf('.');
            var scoped = separator >= 0;
            var name = "@" + definition.ManagedName[(separator + 1)..];
            var access = AccessName(definition.Type.QualifiedName);
            if (scoped)
            {
                output.Append("\nnamespace ").Append(CSharpGenerator.Escape(definition.ManagedName[..separator])).Append("\n{\n");
            }
            output.Append("    public enum ").Append(name).Append(" : ").Append(type.ManagedKeyword).Append("\n    {\n");
            foreach (var member in type.Values)
            {
                output.Append("        @").Append(member.Name).Append(" = ").Append(member.Value).Append(",\n");
            }
            output.Append("    }\n\n    public static class ").Append(access).Append("\n    {\n")
                .Append("        public static ").Append(type.ManagedKeyword).Append(" ToBoundary(").Append(name)
                .Append(" value) => (").Append(type.ManagedKeyword).Append(")value;\n")
                .Append("        public static ").Append(name).Append(" FromBoundary(").Append(type.ManagedKeyword)
                .Append(" value) => (").Append(name).Append(")value;\n    }\n");
            if (scoped)
            {
                output.Append("}\n");
            }
        }
        return output.ToString();
    }
}
