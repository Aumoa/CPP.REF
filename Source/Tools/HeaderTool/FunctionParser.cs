using System.Collections.Immutable;

namespace HeaderTool;

public static partial class MetadataGenerator
{
    // Deliberately bounded declaration grammar, sharing the normal C++ token stream.
    private static ImmutableArray<ReflectedFunction> ParseFunctions(ImmutableArray<CppToken> tokens,
        int open, int close, bool isStruct, string sourcePath, ISet<int> parsedFunctions)
    {
        var result = ImmutableArray.CreateBuilder<ReflectedFunction>();
        var names = new HashSet<string>(StringComparer.Ordinal);
        var access = isStruct ? "public" : "private";
        for (var index = open + 1; index < close; index++)
        {
            var text = tokens[index].Text;
            if (text == "{")
            {
                index = FindMatchingBrace(tokens, index, sourcePath);
                continue;
            }
            if (text is "public" or "protected" or "private" && tokens[index + 1].Text == ":")
            {
                access = text;
                continue;
            }
            if (text != "LIBEFUNCTION")
            {
                continue;
            }

            parsedFunctions.Add(index);
            var line = tokens[index].Line;
            var end = FindCallEnd(tokens, index, sourcePath, "LIBEFUNCTION");
            var start = end + 1;
            var (isProperty, managedName) = ParseFunctionAttributes(tokens, index + 2, end, sourcePath, line);
            if (!isProperty && access != "public")
            {
                throw Error(sourcePath, line, "LIBEFUNCTION() currently requires a public instance function; use LIBEFUNCTION(Property) for non-public accessors.");
            }
            var hasVirtualKeyword = start < close && tokens[start].Text == "virtual";
            if (hasVirtualKeyword)
            {
                start++;
            }
            var cursor = start;
            var returnType = ParseValueType(tokens, ref cursor, close, sourcePath, line);
            if (returnType.EndsWith('&') || cursor + 1 >= close || !IsIdentifier(tokens[cursor].Text) ||
                tokens[cursor + 1].Text != "(")
            {
                throw Error(sourcePath, line, "LIBEFUNCTION requires a value return type and an ordinary instance function declaration.");
            }
            var nameIndex = cursor;
            var name = tokens[nameIndex].Text;
            string? property = null;
            if (isProperty)
            {
                var prefix = name.StartsWith("Is", StringComparison.Ordinal) ? 2 :
                    name.StartsWith("Get", StringComparison.Ordinal) || name.StartsWith("Set", StringComparison.Ordinal) ? 3 : 0;
                if (prefix == 0 || name.Length == prefix)
                {
                    throw Error(sourcePath, line, "LIBEFUNCTION(Property) requires an Is/Get/Set prefix and a nonempty property name.");
                }
                property = managedName ?? name[prefix..];
            }
            if (!names.Add(name))
            {
                throw Error(sourcePath, line, $"Overloaded LIBEFUNCTION {name} is not supported.");
            }
            var parameterEnd = FindCallEnd(tokens, nameIndex, sourcePath, "LIBEFUNCTION parameter list");
            var parameters = ParseParameters(tokens, nameIndex + 2, parameterEnd, sourcePath, line);
            var suffixStart = parameterEnd + 1;
            var suffix = suffixStart;
            while (suffix < close && tokens[suffix].Text is "const" or "noexcept" or "override" or "final")
            {
                suffix++;
            }
            var qualifiers = tokens.Skip(suffixStart).Take(suffix - suffixStart).Select(token => token.Text).ToHashSet(StringComparer.Ordinal);
            var isPureVirtual = suffix + 1 < close && tokens[suffix].Text == "=" && tokens[suffix + 1].Text == "0";
            if (isPureVirtual)
            {
                suffix += 2;
            }
            if (suffix >= close || tokens[suffix].Text is not (";" or "{"))
            {
                throw Error(sourcePath, line, $"Unsupported LIBEFUNCTION declaration for {name}; only const/noexcept/override/final qualifiers are supported.");
            }
            var exposedName = managedName ?? name;
            if (!isProperty && IsReservedManagedFunctionName(exposedName))
            {
                throw Error(sourcePath, line, $"LIBEFUNCTION name {exposedName} conflicts with the managed Object API.");
            }
            result.Add(new(name, line, tokens.Skip(suffixStart).Take(suffix - suffixStart).Any(token => token.Text == "const"),
                returnType)
            {
                Parameters = parameters,
                Access = access,
                PropertyName = property,
                ManagedNameOverride = isProperty ? null : managedName,
                IsVirtual = hasVirtualKeyword || qualifiers.Contains("override") || qualifiers.Contains("final") || isPureVirtual,
                IsOverride = qualifiers.Contains("override"),
                IsFinal = qualifiers.Contains("final"),
                IsNoexcept = qualifiers.Contains("noexcept"),
                IsPureVirtual = isPureVirtual,
            });
            index = suffix - 1;
        }
        return result.ToImmutable();
    }

    private static (bool IsProperty, string? Name) ParseFunctionAttributes(ImmutableArray<CppToken> tokens,
        int start, int end, string sourcePath, int line)
    {
        var isProperty = false;
        string? name = null;
        for (var index = start; index < end;)
        {
            var attribute = tokens[index++].Text;
            switch (attribute)
            {
                case "Property":
                    if (isProperty)
                    {
                        throw Error(sourcePath, line, "Duplicate LIBEFUNCTION attribute Property.");
                    }
                    if (index < end && tokens[index].Text == "=")
                    {
                        throw Error(sourcePath, line, "LIBEFUNCTION Property is a flag and takes no value.");
                    }
                    isProperty = true;
                    break;
                case "Name":
                    if (name is not null)
                    {
                        throw Error(sourcePath, line, "Duplicate LIBEFUNCTION attribute Name.");
                    }
                    if (index + 1 >= end || tokens[index].Text != "=" || !IsIdentifier(tokens[index + 1].Text))
                    {
                        throw Error(sourcePath, line, "Expected LIBEFUNCTION Name=<identifier>.");
                    }
                    name = tokens[index + 1].Text;
                    index += 2;
                    break;
                default:
                    throw Error(sourcePath, line, $"Unknown LIBEFUNCTION attribute '{attribute}'. Use Property or Name=<identifier>.");
            }

            if (index < end && (tokens[index++].Text != "," || index == end))
            {
                throw Error(sourcePath, line, "Expected a comma followed by a LIBEFUNCTION attribute.");
            }
        }
        return (isProperty, name);
    }

    internal static bool IsReservedManagedFunctionName(string name) =>
        name is "Dispose" or "GetType" or "IsAlive" or "InvokeNativeFunction" or "RetainNativeObject" or
            "ReceiveNativeObject" or "TryInvokeNativeVirtual" or "InvokeNativeTask";

    private static ImmutableArray<ReflectedParameter> ParseParameters(ImmutableArray<CppToken> tokens,
        int start, int end, string sourcePath, int line)
    {
        if (start == end || (end == start + 1 && tokens[start].Text == "void"))
        {
            return [];
        }

        var parameters = new List<(string Type, string? Name, bool HasCancellationDefault)>();
        var names = new HashSet<string>(StringComparer.Ordinal);
        for (var index = start; index < end;)
        {
            var type = ParseValueType(tokens, ref index, end, sourcePath, line);
            if (type == "void")
            {
                throw Error(sourcePath, line, "LIBEFUNCTION parameters cannot have void type.");
            }
            string? name = null;
            if (index < end && IsIdentifier(tokens[index].Text))
            {
                name = tokens[index++].Text;
                if (!names.Add(name))
                {
                    throw Error(sourcePath, line, $"Duplicate LIBEFUNCTION parameter {name}.");
                }
            }
            var hasCancellationDefault = type is ("CancellationToken" or "libe::CancellationToken" or "::libe::CancellationToken") &&
                index + 3 == end && tokens[index].Text == "=" && tokens[index + 1].Text == "{" && tokens[index + 2].Text == "}";
            if (hasCancellationDefault)
            {
                index += 3;
            }
            parameters.Add((type, name, hasCancellationDefault));
            if (index == end)
            {
                break;
            }
            if (tokens[index].Text != "," || ++index == end)
            {
                throw Error(sourcePath, line, "Unsupported LIBEFUNCTION parameter. Only a trailing CancellationToken accepts an empty default.");
            }
        }

        var result = ImmutableArray.CreateBuilder<ReflectedParameter>();
        for (var index = 0; index < parameters.Count; index++)
        {
            var parameter = parameters[index];
            var name = parameter.Name;
            if (name is null)
            {
                name = "arg" + index;
                while (!names.Add(name))
                {
                    name += "Value";
                }
            }
            result.Add(new(parameter.Type, name)
            {
                HasCancellationDefault = parameter.HasCancellationDefault,
            });
        }
        return result.ToImmutable();
    }
    private static string ParseValueType(ImmutableArray<CppToken> tokens, ref int index, int end,
        string sourcePath, int line, bool preserveConst = false)
    {
        var isConst = index < end && tokens[index].Text == "const";
        if (isConst)
        {
            index++;
        }
        var name = "";
        if (index < end && tokens[index].Text == "::")
        {
            name = "::";
            index++;
        }
        if (index >= end || !IsIdentifier(tokens[index].Text))
        {
            throw Error(sourcePath, line, "Unsupported LIBEFUNCTION value type.");
        }
        name += tokens[index++].Text;
        while (index + 1 < end && tokens[index].Text == "::" && IsIdentifier(tokens[index + 1].Text))
        {
            name += "::" + tokens[index + 1].Text;
            index += 2;
        }
        if (index < end && tokens[index].Text == "<")
        {
            index++;
            var argument = name is ("Task" or "libe::Task" or "::libe::Task") && index < end && tokens[index].Text == ">"
                ? "void"
                : ParseValueType(tokens, ref index, end, sourcePath, line, preserveConst: true);
            if (index >= end || tokens[index++].Text != ">")
            {
                throw Error(sourcePath, line, "LIBEFUNCTION expects one supported template argument.");
            }
            name += "<" + argument + ">";
        }
        if (index < end && tokens[index].Text == "const")
        {
            isConst = true;
            index++;
        }
        if (index < end && tokens[index].Text == "&")
        {
            index++;
            if (!isConst || (index < end && tokens[index].Text == "&"))
            {
                throw Error(sourcePath, line, "LIBEFUNCTION mutable and rvalue references are not supported.");
            }
            return "const " + name + "&";
        }
        return isConst && preserveConst ? "const " + name : name;
    }

}
