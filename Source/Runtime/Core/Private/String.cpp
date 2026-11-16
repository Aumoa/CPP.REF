#include "String_.h"

#include <algorithm>
#include <stdexcept>

namespace libe
{
    namespace
    {
        // Unicode White_Space code points, all of which fit in one UTF-16 code unit.
        constexpr std::u16string_view WhiteSpace = u"\u0009\u000A\u000B\u000C\u000D\u0020\u0085\u00A0\u1680\u2000\u2001\u2002\u2003\u2004\u2005\u2006\u2007\u2008\u2009\u200A\u2028\u2029\u202F\u205F\u3000";

        bool HasOption(StringSplitOptions options, StringSplitOptions option) noexcept
        {
            return (static_cast<int>(options) & static_cast<int>(option)) != 0;
        }
    }

    String String::Trim() const
    {
        return Trim(WhiteSpace);
    }

    String String::TrimStart() const
    {
        return TrimStart(WhiteSpace);
    }

    String String::TrimEnd() const
    {
        return TrimEnd(WhiteSpace);
    }

    String String::Trim(std::u16string_view characters) const
    {
        const auto start = View().find_first_not_of(characters);
        if (start == NotFound)
        {
            return String();
        }
        const auto end = View().find_last_not_of(characters);
        return Substring(start, end - start + 1);
    }

    String String::TrimStart(std::u16string_view characters) const
    {
        const auto start = View().find_first_not_of(characters);
        return start == NotFound ? String() : Substring(start);
    }

    String String::TrimEnd(std::u16string_view characters) const
    {
        const auto end = View().find_last_not_of(characters);
        return end == NotFound ? String() : Substring(0, end + 1);
    }

    bool String::IsWhiteSpace() const noexcept
    {
        return View().find_first_not_of(WhiteSpace) == NotFound;
    }

    String String::Replace(std::u16string_view oldValue, std::u16string_view newValue) const
    {
        if (oldValue.empty())
        {
            throw std::invalid_argument("oldValue must not be empty");
        }
        std::u16string result;
        std::size_t start = 0;
        while (true)
        {
            const auto match = View().find(oldValue, start);
            if (match == NotFound)
            {
                result.append(View().substr(start));
                break;
            }
            result.append(View().substr(start, match - start));
            result.append(newValue);
            start = match + oldValue.size();
        }
        return String(std::move(result), std::in_place);
    }

    String String::Replace(char16_t oldValue, char16_t newValue) const
    {
        std::u16string result(View());
        std::replace(result.begin(), result.end(), oldValue, newValue);
        return String(std::move(result), std::in_place);
    }

    String String::ReplaceAt(std::size_t index, std::size_t length, std::u16string_view value) const
    {
        if (index > Length())
        {
            throw std::out_of_range("index exceeds string length");
        }
        std::u16string result(View());
        result.replace(index, length, value);
        return String(std::move(result), std::in_place);
    }

    String String::Insert(std::size_t index, std::u16string_view value) const
    {
        return ReplaceAt(index, 0, value);
    }

    String String::Remove(std::size_t index, std::size_t length) const
    {
        return ReplaceAt(index, length, u"");
    }

    String String::Quotes(char16_t quote) const
    {
        std::u16string result;
        result.push_back(quote);
        result.append(View());
        result.push_back(quote);
        return String(std::move(result), std::in_place);
    }

    std::vector<String> String::Split(char16_t separator, StringSplitOptions options) const
    {
        return SplitImpl(std::u16string_view(&separator, 1), false, options);
    }

    std::vector<String> String::Split(std::u16string_view separator, StringSplitOptions options) const
    {
        if (separator.empty())
        {
            throw std::invalid_argument("separator must not be empty");
        }
        return SplitImpl(separator, false, options);
    }

    std::vector<String> String::SplitAny(std::u16string_view separators, StringSplitOptions options) const
    {
        return SplitImpl(separators, true, options);
    }

    std::vector<String> String::SplitImpl(std::u16string_view separators, bool any, StringSplitOptions options) const
    {
        std::vector<String> result;
        std::size_t start = 0;
        while (true)
        {
            const auto match = any ? View().find_first_of(separators, start) : View().find(separators, start);
            const auto end = match == NotFound ? Length() : match;
            String entry = Substring(start, end - start);
            if (HasOption(options, StringSplitOptions::TrimEntries))
            {
                entry = entry.Trim();
            }
            if (!entry.IsEmpty() || !HasOption(options, StringSplitOptions::RemoveEmptyEntries))
            {
                result.push_back(std::move(entry));
            }
            if (match == NotFound)
            {
                break;
            }
            start = match + (any ? 1 : separators.size());
        }
        return result;
    }

    String String::Concat(std::span<const String> values)
    {
        return Join(u"", values);
    }

    String String::Join(std::u16string_view separator, std::span<const String> values)
    {
        std::u16string result;
        bool first = true;
        for (const String& value : values)
        {
            if (!first)
            {
                result.append(separator);
            }
            result.append(value.View());
            first = false;
        }
        return String(std::move(result), std::in_place);
    }
}
