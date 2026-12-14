using System.Collections.Concurrent;
using System.Collections.Immutable;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace HeaderTool;

public sealed record ReflectedField(string Name, string Type, string Access, int Line,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] string? FormerlySerializedAs = null);

public sealed record ReflectedType(
    string Name,
    string QualifiedName,
    string? BaseType,
    string Source,
    int Line,
    int BodyLine = 0,
    bool IsStruct = false,
    string BodyAccess = "private",
    [property: JsonIgnore] string? BaseTypeSpelling = null,
    bool IsFinal = false)
{
    public bool IsValueType
    {
        get;
        init;
    }

    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool IsNativeOnly
    {
        get;
        init;
    }

    public ImmutableArray<ReflectedField> Fields
    {
        get;
        init;
    } = [];

    public ReflectedEnum? Enum
    {
        get;
        init;
    }

    public ImmutableArray<ReflectedFunction> Functions
    {
        get;
        init;
    } = [];
}

public sealed record ValueConversion(string ManagedType, string NativeBoundaryType, string ManagedBoundaryType,
    string NativeToBoundary, string NativeFromBoundary, string ManagedToBoundary, string ManagedFromBoundary,
    string NativeHeader, int BoundarySize, string ContractId, bool ManagedScopedArgument = false);

public sealed record ObjectConversion(string NativeType, string ManagedType, bool IsRequired, string? NativeHeader = null)
{
    public string ManagedSpelling => ManagedType + (IsRequired ? "" : "?");
}

public sealed record ReflectedParameter(string Type, string Name)
{
    public bool HasCancellationDefault { get; init; }
    public bool IsCancellationToken { get; init; }
    public int ArgumentWords => IsCancellationToken ? 2 : ReflectedFunction.GetWordCount(Conversion, ObjectConversion);

    public ObjectConversion? ObjectConversion
    {
        get;
        init;
    }

    public ValueConversion? Conversion
    {
        get;
        init;
    }
}

public sealed record ReflectedFunction(string Name, int Line, bool IsConst = false, string ReturnType = "void")
{
    public int ArgumentWords => Parameters.Sum(parameter => parameter.ArgumentWords);

    public string? TaskResultType { get; init; }
    public int ResultWords => TaskResultType is not null ? 2 : ValueResultWords;
    public int ValueResultWords => (TaskResultType ?? ReturnType) == "void" ? 0 : GetWordCount(ReturnConversion, ReturnObject);

    internal static int GetWordCount(ValueConversion? conversion, ObjectConversion? objectConversion) =>
        objectConversion is not null ? 2 : conversion is null ? 1 : (conversion.BoundarySize + 3) / 4;

    public bool IsVirtual
    {
        get;
        init;
    }

    public bool IsOverride
    {
        get;
        init;
    }

    public bool IsFinal
    {
        get;
        init;
    }

    public bool IsNoexcept
    {
        get;
        init;
    }

    public bool IsPureVirtual
    {
        get;
        init;
    }

    public string Access
    {
        get;
        init;
    } = "public";

    public string? PropertyName
    {
        get;
        init;
    }

    public string? ManagedNameOverride
    {
        get;
        init;
    }

    public string GetManagedName() => ManagedNameOverride ?? Name;

    public string GetBindingName(string nativeType) =>
        "LibeFn_" + Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(
            System.Text.Encoding.UTF8.GetBytes(GetBindingSignature(nativeType)))).ToLowerInvariant();

    public string GetBindingSignature(string nativeType) =>
        nativeType + "::" + Name + "(" + string.Join(",", Parameters.Select(parameter => parameter.Type)) + ")" +
        (IsConst ? " const" : "") + "->" + ReturnType + string.Concat(
            Parameters.Select(parameter => parameter.Conversion).Append(ReturnConversion)
                .Where(conversion => conversion is not null).Select(conversion => "|" + conversion!.ContractId)) + string.Concat(
            Parameters.Select(parameter => parameter.ObjectConversion).Append(ReturnObject)
                .OfType<ObjectConversion>().Select(conversion => "|object-v1:" + conversion.NativeType + ":" +
                    conversion.ManagedSpelling));

    public ObjectConversion? ReturnObject
    {
        get;
        init;
    }

    public ValueConversion? ReturnConversion
    {
        get;
        init;
    }

    public ImmutableArray<ReflectedParameter> Parameters
    {
        get;
        init;
    } = [];
}

public sealed record ReflectionMetadata(
    int SchemaVersion,
    string Module,
    ImmutableArray<ReflectedType> Types);

public sealed record MetadataOutput(string Path, ReflectionMetadata Metadata);

public static partial class MetadataGenerator
{
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        WriteIndented = true,
    };

    public static async Task<MetadataOutput> GenerateAsync(
        string projectRoot,
        string module,
        string moduleDirectory,
        CancellationToken cancellationToken = default,
        IReadOnlyList<string>? includePaths = null,
        ImmutableArray<ReflectedType> suppliedTypes = default,
        string? outputProjectRoot = null)
    {
        projectRoot = Path.GetFullPath(projectRoot);
        moduleDirectory = Path.GetFullPath(moduleDirectory);
        ValidateModule(module);
        ValidateProjectPaths(projectRoot, moduleDirectory);

        if (!Directory.EnumerateFiles(projectRoot).Any(path => Path.GetExtension(path).Equals(".libeproj", StringComparison.OrdinalIgnoreCase)))
        {
            throw new InvalidOperationException($"No project manifest found in project root '{projectRoot}'.");
        }

        var includeDirectories = includePaths ?? [Path.Combine(moduleDirectory, "Public"), Path.Combine(moduleDirectory, "Private")];
        var types = suppliedTypes.IsDefault
            ? await ReadTypesAsync(moduleDirectory, includeDirectories, cancellationToken)
            : suppliedTypes;

        var metadata = new ReflectionMetadata(1, module, types);
        var modulePath = module.Replace('.', Path.DirectorySeparatorChar);
        var outputPath = Path.Combine(outputProjectRoot ?? projectRoot, "Artifacts", "Generated", "Reflection", modulePath, "TypeMetadata.json");
        var serialized = JsonSerializer.SerializeToUtf8Bytes(metadata, JsonOptions);
        await WriteIfChangedAsync(outputPath, serialized, cancellationToken);
        return new(outputPath, metadata);
    }

    public static async Task<ImmutableArray<ReflectedType>> ReadTypesAsync(string moduleDirectory,
        IReadOnlyList<string> includeDirectories, CancellationToken cancellationToken = default)
    {
        var headers = includeDirectories.SelectMany(EnumerateHeaders)
            .Distinct(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal).ToArray();
        var discovered = new ConcurrentBag<ReflectedType>();
        var options = new ParallelOptions
        {
            CancellationToken = cancellationToken,
            MaxDegreeOfParallelism = Math.Max(1, Math.Min(Environment.ProcessorCount, 8)),
        };

        await Parallel.ForEachAsync(headers, options, async (header, token) =>
        {
            var contents = await File.ReadAllTextAsync(header, token);
            var relativePath = NormalizePath(Path.GetRelativePath(moduleDirectory, header));
            foreach (var reflectedType in ParseHeader(contents, relativePath))
            {
                discovered.Add(reflectedType);
            }
        });

        var types = discovered
            .OrderBy(type => type.QualifiedName, StringComparer.Ordinal)
            .ThenBy(type => type.Source, StringComparer.Ordinal)
            .ToImmutableArray();

        var duplicate = types.GroupBy(type => type.QualifiedName, StringComparer.Ordinal)
            .FirstOrDefault(group => group.Count() > 1);
        if (duplicate is not null)
        {
            throw new InvalidOperationException($"Duplicate reflected type '{duplicate.Key}'.");
        }

        return types;
    }

    private static IEnumerable<string> EnumerateHeaders(string includeDirectory)
    {
        if (!Directory.Exists(includeDirectory))
        {
            yield break;
        }

        var pending = new Stack<string>();
        pending.Push(includeDirectory);
        while (pending.TryPop(out var directory))
        {
            foreach (var entry in Directory.EnumerateFileSystemEntries(directory).Order(StringComparer.Ordinal))
            {
                var attributes = File.GetAttributes(entry);
                if ((attributes & FileAttributes.ReparsePoint) != 0)
                {
                    continue;
                }

                if ((attributes & FileAttributes.Directory) != 0)
                {
                    pending.Push(entry);
                    continue;
                }

                if (Path.GetExtension(entry) is ".h" or ".hpp")
                {
                    yield return entry;
                }
            }
        }
    }

    public static ImmutableArray<ReflectedType> ParseHeader(string source, string sourcePath)
    {
        var tokens = CppTokenizer.Tokenize(source);
        var types = ImmutableArray.CreateBuilder<ReflectedType>();
        var namespaceScopes = NamespaceScopes.Create(tokens);
        var parsedFunctions = new HashSet<int>();
        var parsedFields = new HashSet<int>();

        for (var index = 0; index < tokens.Length; index++)
        {
            if (tokens[index].Text is not ("LIBECLASS" or "LIBESTRUCT" or "LIBEENUM"))
            {
                continue;
            }

            if (index > 0 && tokens[index - 1].Text == ">")
            {
                throw Error(sourcePath, tokens[index].Line, "Template reflected classes are not supported in metadata v1.");
            }

            var isValueType = tokens[index].Text == "LIBESTRUCT";
            var annotationEnd = FindCallEnd(tokens, index, sourcePath, tokens[index].Text);
            if (tokens[index].Text == "LIBEENUM")
            {
                if (namespaceScopes.IsAnonymousAt(index) || !namespaceScopes.IsAtNamespaceScope(index))
                {
                    throw Error(sourcePath, tokens[index].Line, "LIBEENUM requires a declaration at named namespace or global scope.");
                }
                types.Add(ParseEnum(tokens, index, annotationEnd + 1, sourcePath, namespaceScopes.At(index)));
                index = annotationEnd;
                continue;
            }
            var isNativeOnly = isValueType && annotationEnd == index + 3 && tokens[index + 2].Text == "NativeOnly";
            if (isValueType && annotationEnd != index + 2 && !isNativeOnly)
            {
                throw Error(sourcePath, tokens[index].Line, "LIBESTRUCT accepts only the optional NativeOnly marker.");
            }
            var classIndex = FindClassDeclaration(tokens, annotationEnd + 1, sourcePath, tokens[index].Line);
            var classNameIndex = FindClassName(tokens, classIndex, sourcePath);
            var bodyIndex = FindClassBody(tokens, classNameIndex + 1, sourcePath);
            var classEnd = FindMatchingBrace(tokens, bodyIndex, sourcePath);
            var bodyMacros = FindTopLevelBodyMacros(tokens, bodyIndex, classEnd, sourcePath);
            if (bodyMacros.Count != 1)
            {
                throw Error(sourcePath, tokens[index].Line,
                    $"A reflected class must contain exactly one GENERATED_BODY() at class scope; found {bodyMacros.Count}.");
            }

            var name = tokens[classNameIndex].Text;
            if (namespaceScopes.IsAnonymousAt(index))
            {
                throw Error(sourcePath, tokens[index].Line, "Reflected types in anonymous namespaces are not supported.");
            }

            var namespaces = namespaceScopes.At(index);
            var qualifiedName = namespaces.IsEmpty ? name : string.Join("::", namespaces) + "::" + name;
            var (baseType, baseTypeSpelling) = ParseBaseType(tokens, classNameIndex + 1, bodyIndex, namespaces, sourcePath);
            var bodyLine = bodyMacros[0];
            var isStruct = tokens[classIndex].Text == "struct";
            if (isValueType && (!isStruct || baseType is not null))
            {
                throw Error(sourcePath, tokens[index].Line, "LIBESTRUCT requires a struct without inheritance.");
            }
            var access = isStruct ? "public" : "private";
            var depth = 0;
            for (var bodyToken = bodyIndex + 1; bodyToken < classEnd; bodyToken++)
            {
                var token = tokens[bodyToken].Text;
                if (depth == 0 && token == "GENERATED_BODY")
                {
                    break;
                }

                if (depth == 0 && token is "public" or "protected" or "private" &&
                    bodyToken + 1 < classEnd && tokens[bodyToken + 1].Text == ":")
                {
                    access = token;
                }

                if (token == "{")
                {
                    depth++;
                }
                else if (token == "}")
                {
                    depth--;
                }
            }

            types.Add(new(name, qualifiedName, baseType, sourcePath, tokens[index].Line, bodyLine, isStruct, access, baseTypeSpelling,
                tokens.Skip(classNameIndex + 1).Take(bodyIndex - classNameIndex - 1).Any(token => token.Text == "final"))
            {
                IsValueType = isValueType,
                IsNativeOnly = isNativeOnly,
                Fields = ParseFields(tokens, bodyIndex, classEnd, isStruct, sourcePath, parsedFields),
                Functions = ParseFunctions(tokens, bodyIndex, classEnd, isStruct, sourcePath, parsedFunctions),
            });
            index = annotationEnd;
        }

        for (var index = 0; index < tokens.Length; index++)
        {
            if (tokens[index].Text == "LIBEPROPERTY" && !parsedFields.Contains(index))
            {
                throw Error(sourcePath, tokens[index].Line, "LIBEPROPERTY must annotate a field at reflected class scope.");
            }
            if (tokens[index].Text == "LIBEFUNCTION" && !parsedFunctions.Contains(index))
            {
                throw Error(sourcePath, tokens[index].Line, "LIBEFUNCTION must annotate a member at reflected class scope.");
            }
        }
        return types.ToImmutable();
    }

    private static int FindCallEnd(ImmutableArray<CppToken> tokens, int callIndex, string sourcePath, string name)
    {
        var open = callIndex + 1;
        if (open >= tokens.Length || tokens[open].Text != "(")
        {
            throw Error(sourcePath, tokens[callIndex].Line, $"{name} must be followed by parentheses.");
        }

        var depth = 0;
        for (var index = open; index < tokens.Length; index++)
        {
            if (tokens[index].Text == "(")
            {
                depth++;
            }
            else if (tokens[index].Text == ")" && --depth == 0)
            {
                return index;
            }
        }

        throw Error(sourcePath, tokens[callIndex].Line, $"Unterminated {name} annotation.");
    }

    private static int FindClassDeclaration(ImmutableArray<CppToken> tokens, int start, string sourcePath, int line)
    {
        for (var index = start; index < tokens.Length; index++)
        {
            if (tokens[index].Text is "class" or "struct")
            {
                return index;
            }

            if (tokens[index].Text is ";" or "LIBECLASS" or "LIBESTRUCT" or "{")
            {
                break;
            }
        }

        throw Error(sourcePath, line, "LIBECLASS() must precede a class or struct definition.");
    }

    private static int FindClassName(ImmutableArray<CppToken> tokens, int classIndex, string sourcePath)
    {
        for (var index = classIndex + 1; index < tokens.Length; index++)
        {
            var text = tokens[index].Text;
            if (text is ":" or "{")
            {
                break;
            }

            if (IsIdentifier(text) && text != "final" && !IsExportMacro(text))
            {
                return index;
            }
        }

        throw Error(sourcePath, tokens[classIndex].Line, "Cannot determine the reflected class name.");
    }

    private static int FindClassBody(ImmutableArray<CppToken> tokens, int start, string sourcePath)
    {
        for (var index = start; index < tokens.Length; index++)
        {
            if (tokens[index].Text == "{")
            {
                return index;
            }

            if (tokens[index].Text == ";")
            {
                break;
            }
        }

        throw Error(sourcePath, tokens[start - 1].Line, "Reflected forward declarations are not supported.");
    }

    private static int FindMatchingBrace(ImmutableArray<CppToken> tokens, int open, string sourcePath)
    {
        var depth = 0;
        for (var index = open; index < tokens.Length; index++)
        {
            if (tokens[index].Text == "{")
            {
                depth++;
            }
            else if (tokens[index].Text == "}" && --depth == 0)
            {
                return index;
            }
        }

        throw Error(sourcePath, tokens[open].Line, "Unterminated reflected class definition.");
    }

    private static List<int> FindTopLevelBodyMacros(ImmutableArray<CppToken> tokens, int open, int close, string sourcePath)
    {
        var lines = new List<int>();
        var depth = 0;
        for (var index = open + 1; index < close; index++)
        {
            if (tokens[index].Text == "GENERATED_BODY" && depth == 0)
            {
                _ = FindCallEnd(tokens, index, sourcePath, "GENERATED_BODY");
                lines.Add(tokens[index].Line);
            }

            if (tokens[index].Text == "{")
            {
                depth++;
            }
            else if (tokens[index].Text == "}")
            {
                depth--;
            }
        }

        return lines;
    }

    private static (string? Qualified, string? Spelling) ParseBaseType(
        ImmutableArray<CppToken> tokens,
        int start,
        int body,
        ImmutableArray<string> namespaces,
        string sourcePath)
    {
        var colon = -1;
        for (var index = start; index < body; index++)
        {
            if (tokens[index].Text == ":")
            {
                colon = index;
                break;
            }
        }

        if (colon < 0)
        {
            return (null, null);
        }

        var parts = new List<string>();
        for (var index = colon + 1; index < body; index++)
        {
            var token = tokens[index].Text;
            if (token == ",")
            {
                throw Error(sourcePath, tokens[colon].Line, "Multiple direct base classes are not supported in metadata v1.");
            }

            if (token is "public" or "protected" or "private" or "virtual")
            {
                continue;
            }

            if (token == "<")
            {
                throw Error(sourcePath, tokens[colon].Line, "Template base classes are not supported in reflection metadata v1.");
            }

            if (IsIdentifier(token) || token == "::")
            {
                parts.Add(token);
            }
        }

        if (parts.Count == 0)
        {
            return (null, null);
        }

        var baseName = string.Concat(parts);
        if (baseName.StartsWith("::", StringComparison.Ordinal))
        {
            return (baseName[2..], baseName);
        }

        var qualified = baseName.Contains("::", StringComparison.Ordinal) || namespaces.IsEmpty
            ? baseName
            : string.Join("::", namespaces) + "::" + baseName;
        return (qualified, baseName);
    }

    private static bool IsIdentifier(string value) => value.Length > 0 &&
        (char.IsLetter(value[0]) || value[0] == '_') && value.Skip(1).All(character => char.IsLetterOrDigit(character) || character == '_');

    private static bool IsExportMacro(string value) => value.EndsWith("_API", StringComparison.Ordinal) &&
        value.All(character => !char.IsLetter(character) || char.IsUpper(character));

    private static string NormalizePath(string path) => path.Replace(Path.DirectorySeparatorChar, '/');

    private static void ValidateModule(string module)
    {
        if (!ModulePattern().IsMatch(module))
        {
            throw new InvalidOperationException($"Invalid module ID '{module}'.");
        }
    }

    private static void ValidateProjectPaths(string projectRoot, string moduleDirectory)
    {
        var relative = Path.GetRelativePath(projectRoot, moduleDirectory);
        if (Path.IsPathRooted(relative) || relative == ".." || relative.StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal))
        {
            throw new InvalidOperationException("Module directory must be inside the project root.");
        }

        if (!Directory.Exists(moduleDirectory))
        {
            throw new DirectoryNotFoundException($"Module directory does not exist: {moduleDirectory}");
        }
    }

    private static async Task WriteIfChangedAsync(string path, byte[] contents, CancellationToken cancellationToken)
    {
        if (File.Exists(path) && (await File.ReadAllBytesAsync(path, cancellationToken)).AsSpan().SequenceEqual(contents))
        {
            return;
        }

        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            await File.WriteAllBytesAsync(temporary, contents, cancellationToken);
            File.Move(temporary, path, overwrite: true);
        }
        finally
        {
            if (File.Exists(temporary))
            {
                File.Delete(temporary);
            }
        }
    }

    private static InvalidOperationException Error(string path, int line, string message) =>
        new($"{path}:{line}: {message}");

    [GeneratedRegex("^[A-Za-z_][A-Za-z0-9_]*(\\.[A-Za-z_][A-Za-z0-9_]*)*$", RegexOptions.CultureInvariant)]
    private static partial Regex ModulePattern();

    private readonly record struct CppToken(string Text, int Line);

    private sealed class NamespaceScopes
    {
        private readonly ImmutableArray<(int Start, int End, string Name)> m_scopes;
        private readonly int[] m_depths;

        private NamespaceScopes(ImmutableArray<(int Start, int End, string Name)> scopes, int[] depths)
        {
            m_scopes = scopes;
            m_depths = depths;
        }

        public bool IsAtNamespaceScope(int tokenIndex) => m_depths[tokenIndex] ==
            m_scopes.Count(scope => scope.Start < tokenIndex && tokenIndex < scope.End);

        public bool IsAnonymousAt(int tokenIndex) => m_scopes.Any(scope =>
            scope.Start < tokenIndex && tokenIndex < scope.End && scope.Name.Length == 0);

        public ImmutableArray<string> At(int tokenIndex) => m_scopes
            .Where(scope => scope.Start < tokenIndex && tokenIndex < scope.End)
            .OrderBy(scope => scope.Start)
            .Select(scope => scope.Name)
            .Where(name => name.Length > 0)
            .ToImmutableArray();

        public static NamespaceScopes Create(ImmutableArray<CppToken> tokens)
        {
            var pendingNamespaces = new Dictionary<int, string>();
            for (var index = 0; index < tokens.Length; index++)
            {
                if (tokens[index].Text != "namespace")
                {
                    continue;
                }

                var names = new List<string>();
                var open = -1;
                for (var next = index + 1; next < tokens.Length; next++)
                {
                    if (tokens[next].Text == "{")
                    {
                        open = next;
                        break;
                    }

                    if (tokens[next].Text is "=" or ";")
                    {
                        break;
                    }

                    if (IsIdentifier(tokens[next].Text) && tokens[next].Text != "inline")
                    {
                        names.Add(tokens[next].Text);
                    }
                }

                if (open >= 0)
                {
                    pendingNamespaces.Add(open, string.Join("::", names));
                }
            }

            var scopes = ImmutableArray.CreateBuilder<(int Start, int End, string Name)>();
            var stack = new Stack<(int Start, int Depth, string Name)>();
            var depths = new int[tokens.Length];
            var braceDepth = 0;
            for (var index = 0; index < tokens.Length; index++)
            {
                depths[index] = braceDepth;
                if (tokens[index].Text == "{")
                {
                    braceDepth++;
                    if (pendingNamespaces.TryGetValue(index, out var name))
                    {
                        stack.Push((index, braceDepth, name));
                    }
                }
                else if (tokens[index].Text == "}")
                {
                    if (stack.TryPeek(out var scope) && scope.Depth == braceDepth)
                    {
                        stack.Pop();
                        scopes.Add((scope.Start, index, scope.Name));
                    }

                    braceDepth--;
                }
            }

            foreach (var scope in stack)
            {
                scopes.Add((scope.Start, tokens.Length, scope.Name));
            }

            return new(scopes.ToImmutable(), depths);
        }
    }

    private static class CppTokenizer
    {
        public static ImmutableArray<CppToken> Tokenize(string source)
        {
            var tokens = ImmutableArray.CreateBuilder<CppToken>();
            var line = 1;
            for (var index = 0; index < source.Length;)
            {
                var current = source[index];
                if (char.IsWhiteSpace(current))
                {
                    if (current == '\n')
                    {
                        line++;
                    }

                    index++;
                    continue;
                }

                if (current == '#' && IsDirectiveStart(source, index))
                {
                    SkipDirective(source, ref index, ref line);
                    continue;
                }

                if (TrySkipRawString(source, ref index, ref line))
                {
                    continue;
                }

                if (current == '/' && index + 1 < source.Length && source[index + 1] == '/')
                {
                    index += 2;
                    while (index < source.Length && source[index] != '\n')
                    {
                        index++;
                    }

                    continue;
                }

                if (current == '/' && index + 1 < source.Length && source[index + 1] == '*')
                {
                    index += 2;
                    while (index + 1 < source.Length && !(source[index] == '*' && source[index + 1] == '/'))
                    {
                        if (source[index] == '\n')
                        {
                            line++;
                        }

                        index++;
                    }

                    index = Math.Min(source.Length, index + 2);
                    continue;
                }

                if (current is '"' or '\'')
                {
                    var literalStart = index;
                    var quote = current;
                    index++;
                    while (index < source.Length)
                    {
                        if (source[index] == '\n')
                        {
                            line++;
                        }

                        if (source[index] == '\\')
                        {
                            index += Math.Min(2, source.Length - index);
                            continue;
                        }

                        if (source[index++] == quote)
                        {
                            break;
                        }
                    }

                    // Preserve the literal only for the field migration annotation.
                    if (quote == '"' && tokens.Count >= 2 && tokens[^2].Text == "FormerlySerializedAs" && tokens[^1].Text == "=")
                    {
                        tokens.Add(new(source[literalStart..index], line));
                    }
                    continue;
                }

                var start = index;
                if (char.IsLetter(current) || current == '_')
                {
                    index++;
                    while (index < source.Length && (char.IsLetterOrDigit(source[index]) || source[index] == '_'))
                    {
                        index++;
                    }
                }
                else if (char.IsAsciiDigit(current))
                {
                    index++;
                    while (index < source.Length && (char.IsAsciiLetterOrDigit(source[index]) ||
                        (source[index] == '\'' && index + 1 < source.Length && char.IsAsciiLetterOrDigit(source[index + 1]))))
                    {
                        index++;
                    }
                }
                else if (current == ':' && index + 1 < source.Length && source[index + 1] == ':')
                {
                    index += 2;
                }
                else
                {
                    index++;
                }

                tokens.Add(new(source[start..index], line));
            }

            return tokens.ToImmutable();
        }

        private static bool IsDirectiveStart(string source, int index)
        {
            for (var cursor = index - 1; cursor >= 0 && source[cursor] != '\n'; cursor--)
            {
                if (!char.IsWhiteSpace(source[cursor]))
                {
                    return false;
                }
            }

            return true;
        }

        private static void SkipDirective(string source, ref int index, ref int line)
        {
            while (index < source.Length)
            {
                var end = source.IndexOf('\n', index);
                if (end < 0)
                {
                    index = source.Length;
                    return;
                }

                var last = end - 1;
                if (last >= index && source[last] == '\r')
                {
                    last--;
                }

                var continues = last >= index && source[last] == '\\';
                index = end + 1;
                line++;
                if (!continues)
                {
                    return;
                }
            }
        }

        private static bool TrySkipRawString(string source, ref int index, ref int line)
        {
            var prefixLength = source.AsSpan(index).StartsWith("u8R\"", StringComparison.Ordinal) ? 4
                : source.AsSpan(index).StartsWith("uR\"", StringComparison.Ordinal) ||
                    source.AsSpan(index).StartsWith("UR\"", StringComparison.Ordinal) ||
                    source.AsSpan(index).StartsWith("LR\"", StringComparison.Ordinal) ? 3
                : source.AsSpan(index).StartsWith("R\"", StringComparison.Ordinal) ? 2
                : 0;
            if (prefixLength == 0)
            {
                return false;
            }

            var delimiterStart = index + prefixLength;
            var openParen = source.IndexOf('(', delimiterStart);
            if (openParen < 0 || openParen - delimiterStart > 16)
            {
                return false;
            }

            var delimiter = source[delimiterStart..openParen];
            var close = source.IndexOf(")" + delimiter + "\"", openParen + 1, StringComparison.Ordinal);
            var end = close < 0 ? source.Length : close + delimiter.Length + 2;
            for (var cursor = index; cursor < end; cursor++)
            {
                if (source[cursor] == '\n')
                {
                    line++;
                }
            }

            index = end;
            return true;
        }
    }
}
