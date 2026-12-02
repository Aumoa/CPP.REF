using System.Collections.Immutable;

namespace HeaderTool;

public static partial class MetadataGenerator
{
    private static ImmutableArray<ReflectedField> ParseFields(ImmutableArray<CppToken> tokens,
        int open, int close, bool isStruct, string sourcePath, ISet<int> parsedFields)
    {
        var fields = ImmutableArray.CreateBuilder<ReflectedField>();
        var access = isStruct ? "public" : "private";
        for (var index = open + 1; index < close; ++index)
        {
            if (tokens[index].Text == "{")
            {
                index = FindMatchingBrace(tokens, index, sourcePath);
                continue;
            }
            if (tokens[index].Text is "private" or "protected" or "public" && tokens[index + 1].Text == ":")
            {
                access = tokens[index].Text;
            }
            if (tokens[index].Text != "LIBEPROPERTY")
            {
                continue;
            }

            parsedFields.Add(index);
            var line = tokens[index].Line;
            var end = FindCallEnd(tokens, index, sourcePath, "LIBEPROPERTY");
            if (end != index + 2)
            {
                throw Error(sourcePath, line, "Only LIBEPROPERTY() is currently supported.");
            }
            var start = end + 1;
            var cursor = start;
            var depth = 0;
            while (cursor < close)
            {
                var text = tokens[cursor].Text;
                if (depth == 0 && text is "=" or "{" or ";")
                {
                    break;
                }
                if (text == "<")
                {
                    ++depth;
                }
                else if (text == ">")
                {
                    --depth;
                }
                else if (text is "*" or "&" or "&&" or "(" or ")" or "[" or "]" or "static" or "const" or "constexpr" or "volatile" ||
                    (depth == 0 && text is "," or ":"))
                {
                    throw Error(sourcePath, line, "LIBEPROPERTY requires one mutable instance value field; pointers, references, arrays and bit-fields are unsupported.");
                }
                ++cursor;
            }
            if (depth != 0 || cursor - start < 2 || !IsIdentifier(tokens[cursor - 1].Text))
            {
                throw Error(sourcePath, line, "Expected a LIBEPROPERTY value field declaration.");
            }
            var name = tokens[cursor - 1].Text;
            var type = string.Join(" ", tokens.Skip(start).Take(cursor - start - 1).Select(token => token.Text));
            if (fields.Any(field => field.Name == name))
            {
                throw Error(sourcePath, line, $"Duplicate serialized field {name}.");
            }
            // Skip complete calls and braced values without treating their commas as declarations.
            for (; cursor < close && tokens[cursor].Text != ";"; ++cursor)
            {
                if (tokens[cursor].Text == "{")
                {
                    cursor = FindMatchingBrace(tokens, cursor, sourcePath);
                }
                else if (tokens[cursor].Text == "(")
                {
                    cursor = FindCallEnd(tokens, cursor - 1, sourcePath, "field initializer");
                }
                else if (tokens[cursor].Text == ",")
                {
                    throw Error(sourcePath, line, "Declare each LIBEPROPERTY field separately.");
                }
            }
            if (cursor >= close)
            {
                throw Error(sourcePath, line, "Unterminated LIBEPROPERTY declaration.");
            }
            fields.Add(new(name, type, access, line));
            index = cursor;
        }
        return fields.ToImmutable();
    }
}
