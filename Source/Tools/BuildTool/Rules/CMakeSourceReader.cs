using System.Collections.Immutable;
using System.Text;
using System.Text.RegularExpressions;
using BuildTool.ProjectModel;

namespace BuildTool.Rules;

// Reads an explicitly selected list variable, not a complete CMake target/configuration.
// No processes, includes, probes, downloads or generated files are executed.
internal sealed class CMakeSourceReader
{
    private sealed record Command(string Name, string[] Arguments, int Line,
        ImmutableArray<(string[] Expression, bool Negate)> Guards, bool InUnsupportedBlock);
    private sealed class Branch
    {
        public required string Kind;
        public List<string[]> Previous = [];
        public string[]? Current;
        public bool HasElse;
    }

    private readonly string path;
    private readonly List<Command> commands;
    private readonly Dictionary<string, string[]> inputs;
    private readonly HashSet<(string Name, int Before)> active = [];

    private CMakeSourceReader(string path, BuildContext context, IReadOnlyDictionary<string, string>? variables)
    {
        this.path = path;
        commands = Parse(File.ReadAllText(path));
        inputs = new(StringComparer.Ordinal)
        {
            ["WIN32"] = [context.Platform == "Windows" ? "ON" : "OFF"],
            ["UNIX"] = [context.Platform == "Linux" ? "ON" : "OFF"],
            ["APPLE"] = ["OFF"],
            ["WINCE"] = ["OFF"],
            ["BUILD_FRAMEWORK"] = ["OFF"],
            ["CMAKE_BUILD_TYPE"] = [context.Configuration.ToString()],
            ["CMAKE_SYSTEM_NAME"] = [context.Platform],
            ["CMAKE_CURRENT_SOURCE_DIR"] = [Path.GetDirectoryName(path)!],
            ["CMAKE_CURRENT_LIST_DIR"] = [Path.GetDirectoryName(path)!],
            ["PROJECT_SOURCE_DIR"] = [Path.GetDirectoryName(path)!],
        };
        foreach (var pair in variables ?? new Dictionary<string, string>())
        {
            inputs[pair.Key] = pair.Value.Split(';', StringSplitOptions.RemoveEmptyEntries);
        }
    }

    public static ThirdPartyDefinition Import(BuildContext context, string id, string version,
        string sourceVariable, IReadOnlyDictionary<string, string>? variables, string file)
    {
        if (!Regex.IsMatch(sourceVariable, @"^[A-Za-z_][A-Za-z0-9_]*$") || Path.IsPathRooted(file))
        {
            throw new InvalidOperationException("CMake import requires a variable name and module-relative CMake file.");
        }
        var path = Manifest.InputPath(context.ProjectDirectory,
            Path.GetRelativePath(context.ProjectDirectory, Path.GetFullPath(file, context.ModuleDirectory)));
        var reader = new CMakeSourceReader(path, context, variables);
        var sources = reader.Resolve(sourceVariable, reader.commands.Count, 1)
            .Select(source => Path.GetRelativePath(context.ModuleDirectory,
                Path.GetFullPath(source, Path.GetDirectoryName(path)!)).Replace(Path.DirectorySeparatorChar, '/')).ToImmutableArray();
        return new()
        {
            Id = id,
            Version = version,
            SourceFiles = sources,
            SolutionFiles = [file],
        };
    }

    private InvalidOperationException Error(int line, string message) =>
        new($"{path}:{line}: CMake source-list import: {message}");

    private string[] Resolve(string name, int before, int line)
    {
        if (inputs.TryGetValue(name, out var input))
        {
            return input;
        }
        if (!active.Add((name, before)))
        {
            throw Error(line, $"cyclic variable '{name}'.");
        }
        try
        {
            List<string>? result = null;
            for (var index = 0; index < before; ++index)
            {
                var command = commands[index];
                var args = command.Arguments;
                var assignment = command.Name is "set" or "unset" or "option" && args.FirstOrDefault() == name;
                var list = command.Name == "list" && args.ElementAtOrDefault(1) == name;
                var unsupportedWrite = !assignment && !list && args.Contains(name, StringComparer.Ordinal)
                    && command.Name is not ("if" or "message" or "mark_as_advanced");
                if (!assignment && !list && !unsupportedWrite)
                {
                    continue;
                }
                if (command.InUnsupportedBlock)
                {
                    throw Error(command.Line, $"'{name}' is referenced in an unsupported function/macro/loop block.");
                }
                if (!command.Guards.All(guard => Evaluate(guard.Expression, index, command.Line) != guard.Negate))
                {
                    continue;
                }
                if (unsupportedWrite)
                {
                    throw Error(command.Line, $"unsupported command '{command.Name}' referencing '{name}'.");
                }
                if (assignment)
                {
                    if (command.Name == "option")
                    {
                        result ??= Expand(args.Skip(2).DefaultIfEmpty("OFF"), index, command.Line).ToList();
                    }
                    else if (command.Name == "unset")
                    {
                        result = null;
                    }
                    else
                    {
                        if (args.Contains("PARENT_SCOPE", StringComparer.Ordinal))
                        {
                            throw Error(command.Line, "PARENT_SCOPE is unsupported.");
                        }
                        result = Expand(args.Skip(1).TakeWhile(value => value != "CACHE"), index, command.Line).ToList();
                    }
                }
                else
                {
                    result ??= [];
                    var values = Expand(args.Skip(2), index, command.Line).ToArray();
                    switch (args[0].ToUpperInvariant())
                    {
                        case "APPEND":
                            result.AddRange(values);
                            break;
                        case "PREPEND":
                            result.InsertRange(0, values);
                            break;
                        case "REMOVE_ITEM":
                            result.RemoveAll(values.Contains);
                            break;
                        case "REMOVE_DUPLICATES" when args.Length == 2:
                            result = result.Distinct(StringComparer.Ordinal).ToList();
                            break;
                        default:
                            throw Error(command.Line, $"unsupported list operation '{args[0]}'.");
                    }
                }
            }
            return result?.ToArray() ?? throw Error(line, $"unresolved variable '{name}'; provide an explicit import variable override.");
        }
        finally
        {
            active.Remove((name, before));
        }
    }

    private IEnumerable<string> Expand(IEnumerable<string> values, int before, int line)
    {
        foreach (var value in values)
        {
            if (value.Contains('\u0001'))
            {
                throw Error(line, "escaped/bracket literal expressions are unsupported in the selected list.");
            }
            if (value.Contains("$<", StringComparison.Ordinal) || value.Contains("$ENV{", StringComparison.Ordinal) ||
                value.Contains("$CACHE{", StringComparison.Ordinal))
            {
                throw Error(line, $"unsupported dynamic expression '{value}'.");
            }
            var expanded = Regex.Replace(value, @"\$\{([A-Za-z_][A-Za-z0-9_]*)\}",
                match => string.Join(';', Resolve(match.Groups[1].Value, before, line)));
            if (expanded.Contains("${", StringComparison.Ordinal))
            {
                throw Error(line, $"unsupported variable expression '{value}'.");
            }
            foreach (var element in expanded.Split(';', StringSplitOptions.RemoveEmptyEntries))
            {
                yield return element;
            }
        }
    }

    private bool Evaluate(string[] tokens, int before, int line)
    {
        var position = 0;
        string Value(string token)
        {
            if (token.Contains("${", StringComparison.Ordinal))
            {
                return string.Join(';', Expand([token], before, line));
            }
            if (inputs.ContainsKey(token) || commands.Take(before).Any(command =>
                command.Name is "set" or "option" && command.Arguments.FirstOrDefault() == token))
            {
                return string.Join(';', Resolve(token, before, line));
            }
            return token;
        }
        bool Truth(string token)
        {
            var value = Value(token).ToUpperInvariant();
            if (value is "ON" or "YES" or "TRUE" or "Y" or "1")
            {
                return true;
            }
            if (value is "OFF" or "NO" or "FALSE" or "N" or "0" or "IGNORE" or "NOTFOUND" or "" || value.EndsWith("-NOTFOUND", StringComparison.Ordinal))
            {
                return false;
            }
            if (double.TryParse(value, System.Globalization.NumberStyles.Float,
                System.Globalization.CultureInfo.InvariantCulture, out var number))
            {
                return number != 0;
            }
            if (inputs.ContainsKey(token) || commands.Take(before).Any(command =>
                command.Name is "set" or "option" && command.Arguments.FirstOrDefault() == token))
            {
                return true;
            }
            throw Error(line, $"unsupported or unresolved condition '{token}'; supply an import variable override.");
        }
        bool Unary()
        {
            if (position >= tokens.Length)
            {
                throw Error(line, "incomplete condition.");
            }
            var token = tokens[position++];
            if (token == "NOT")
            {
                return !Unary();
            }
            if (token == "(")
            {
                var nested = Logical();
                if (position >= tokens.Length || tokens[position++] != ")")
                {
                    throw Error(line, "unbalanced condition.");
                }
                return nested;
            }
            if (position < tokens.Length && tokens[position] is "STREQUAL" or "EQUAL")
            {
                var operation = tokens[position++];
                if (position >= tokens.Length)
                {
                    throw Error(line, "missing comparison operand.");
                }
                var right = Value(tokens[position++]);
                var left = Value(token);
                return operation == "STREQUAL" ? left == right :
                    long.TryParse(left, out var a) && long.TryParse(right, out var b) ? a == b :
                    throw Error(line, "EQUAL requires integers.");
            }
            return Truth(token);
        }
        // CMake gives AND and OR equal precedence, evaluated left to right without short-circuit.
        bool Logical()
        {
            var value = Unary();
            while (position < tokens.Length && tokens[position] is "AND" or "OR")
            {
                var operation = tokens[position++];
                var right = Unary();
                value = operation == "AND" ? value & right : value | right;
            }
            return value;
        }
        var result = Logical();
        if (position != tokens.Length)
        {
            throw Error(line, $"unsupported condition operator '{tokens[position]}'.");
        }
        return result;
    }

    private List<Command> Parse(string text)
    {
        var tokens = new List<(string Text, int Line, bool Structural)>();
        var position = 0;
        var line = 1;
        bool Bracket(out string content)
        {
            content = "";
            var match = Regex.Match(text[position..], @"^\[(=*)\[");
            if (!match.Success)
            {
                return false;
            }
            var start = position + match.Length;
            var endMarker = "]" + match.Groups[1].Value + "]";
            var end = text.IndexOf(endMarker, start, StringComparison.Ordinal);
            if (end < 0)
            {
                throw Error(line, "unterminated bracket argument/comment.");
            }
            content = text[start..end];
            if (content.Contains('$') || content.Contains(';'))
            {
                // Bracket literals do not expand. Reject these instead of misinterpreting them later.
                content = "\u0001" + content;
            }
            line += text[position..(end + endMarker.Length)].Count(character => character == '\n');
            position = end + endMarker.Length;
            return true;
        }
        while (position < text.Length)
        {
            var character = text[position];
            if (char.IsWhiteSpace(character))
            {
                line += character == '\n' ? 1 : 0;
                ++position;
                continue;
            }
            if (character == '#')
            {
                ++position;
                if (position < text.Length && text[position] == '[' && Bracket(out _))
                {
                    continue;
                }
                while (position < text.Length && text[position] != '\n')
                {
                    ++position;
                }
                continue;
            }
            var tokenLine = line;
            if (character == '[' && Bracket(out var bracket))
            {
                tokens.Add((bracket, tokenLine, false));
                continue;
            }
            if (character is '(' or ')')
            {
                tokens.Add((character.ToString(), tokenLine, true));
                ++position;
                continue;
            }
            var quoted = character == '"';
            if (quoted)
            {
                ++position;
            }
            var builder = new StringBuilder();
            var closed = !quoted;
            while (position < text.Length)
            {
                character = text[position];
                if (quoted && character == '"')
                {
                    ++position;
                    closed = true;
                    break;
                }
                if (!quoted && (char.IsWhiteSpace(character) || character is '(' or ')' or '#'))
                {
                    break;
                }
                ++position;
                if (character == '\\')
                {
                    if (position == text.Length)
                    {
                        throw Error(line, "incomplete escape.");
                    }
                    character = text[position++];
                    if (character == '\n')
                    {
                        ++line;
                        continue;
                    }
                    if (character is '$' or ';')
                    {
                        builder.Append('\u0001');
                    }
                    character = character switch
                    {
                        'n' => '\n',
                        'r' => '\r',
                        't' => '\t',
                        _ => character,
                    };
                }
                line += character == '\n' ? 1 : 0;
                builder.Append(character);
            }
            if (!closed)
            {
                throw Error(tokenLine, "unterminated quoted argument.");
            }
            tokens.Add((builder.ToString(), tokenLine, false));
        }

        var result = new List<Command>();
        var blocks = new Stack<Branch>();
        for (var index = 0; index < tokens.Count;)
        {
            var name = tokens[index++];
            if (!Regex.IsMatch(name.Text, @"^[A-Za-z_][A-Za-z0-9_]*$") || index == tokens.Count || tokens[index++].Text != "(")
            {
                throw Error(name.Line, "expected a CMake command.");
            }
            var args = new List<string>();
            var depth = 1;
            while (index < tokens.Count && depth != 0)
            {
                var token = tokens[index++];
                if (token.Structural)
                {
                    depth += token.Text == "(" ? 1 : -1;
                }
                if (depth != 0)
                {
                    args.Add(token.Text);
                }
            }
            if (depth != 0)
            {
                throw Error(name.Line, "unterminated command.");
            }
            var commandName = name.Text.ToLowerInvariant();
            if (commandName is "if" or "function" or "macro" or "foreach" or "while" or "block")
            {
                blocks.Push(new()
                {
                    Kind = commandName,
                    Current = commandName == "if" ? args.ToArray() : null,
                });
            }
            else if (commandName is "else" or "elseif")
            {
                if (!blocks.TryPeek(out var branch) || branch.Kind != "if" || branch.HasElse)
                {
                    throw Error(name.Line, "unexpected else/elseif.");
                }
                branch.Previous.Add(branch.Current!);
                branch.Current = commandName == "elseif" ? args.ToArray() : null;
                branch.HasElse = commandName == "else";
            }
            else if (commandName.StartsWith("end", StringComparison.Ordinal) &&
                commandName is "endif" or "endfunction" or "endmacro" or "endforeach" or "endwhile" or "endblock")
            {
                if (!blocks.TryPop(out var branch) || commandName != "end" + branch.Kind)
                {
                    throw Error(name.Line, "mismatched block end.");
                }
            }
            else
            {
                var guards = blocks.Reverse().Where(block => block.Kind == "if").SelectMany(block =>
                    block.Previous.Select(expression => (expression, true)).Concat(block.Current is null
                        ? [] : new[]
                        {
                            (block.Current, false),
                        })).ToImmutableArray();
                result.Add(new(commandName, args.ToArray(), name.Line, guards, blocks.Any(block => block.Kind != "if")));
            }
        }
        if (blocks.Count != 0)
        {
            throw Error(line, "unterminated block.");
        }
        return result;
    }
}
