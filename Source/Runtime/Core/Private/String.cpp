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

        std::u16string_view TrimUnits(std::u16string_view value) noexcept
        {
            const auto start = value.find_first_not_of(WhiteSpace);
            if (start == std::u16string_view::npos)
            {
                return value.substr(value.size());
            }
            return value.substr(start, value.find_last_not_of(WhiteSpace) - start + 1);
        }

        template<typename Visitor>
        void VisitSplit(std::u16string_view value, std::u16string_view separators,
            bool any, StringSplitOptions options, Visitor visitor)
        {
            std::size_t start = 0;
            while (true)
            {
                const auto match = any ? value.find_first_of(separators, start) : value.find(separators, start);
                const auto end = match == String::NotFound ? value.size() : match;
                auto entry = value.substr(start, end - start);
                if (HasOption(options, StringSplitOptions::TrimEntries))
                {
                    entry = TrimUnits(entry);
                }
                if (!entry.empty() || !HasOption(options, StringSplitOptions::RemoveEmptyEntries))
                {
                    visitor(entry);
                }
                if (match == String::NotFound)
                {
                    break;
                }
                start = match + (any ? 1 : separators.size());
            }
        }
    }

    bool String::Contains(std::u16string_view value, std::size_t startIndex, std::size_t count) const noexcept
    {
        return IndexOf(value, startIndex, count) != NotFound;
    }

    bool String::Contains(char16_t value, std::size_t startIndex, std::size_t count) const noexcept
    {
        return IndexOf(value, startIndex, count) != NotFound;
    }

    std::size_t String::IndexOf(std::u16string_view value, std::size_t startIndex, std::size_t count) const noexcept
    {
        if (startIndex > Length())
        {
            return NotFound;
        }
        const auto offset = View().substr(startIndex, count).find(value);
        return offset == NotFound ? NotFound : startIndex + offset;
    }

    std::size_t String::IndexOf(char16_t value, std::size_t startIndex, std::size_t count) const noexcept
    {
        return IndexOf(std::u16string_view(&value, 1), startIndex, count);
    }

    std::size_t String::IndexOfAny(std::u16string_view values, std::size_t startIndex, std::size_t count) const noexcept
    {
        if (startIndex > Length())
        {
            return NotFound;
        }
        const auto offset = View().substr(startIndex, count).find_first_of(values);
        return offset == NotFound ? NotFound : startIndex + offset;
    }

    std::size_t String::LastIndexOf(std::u16string_view value, std::size_t startIndex, std::size_t count) const noexcept
    {
        // Preserve rfind's empty-needle result without overflowing NotFound + 1.
        if (value.empty())
        {
            return std::min(startIndex, Length());
        }
        if (IsEmpty() || count == 0)
        {
            return NotFound;
        }
        const auto end = std::min(startIndex, Length() - 1) + 1;
        const auto begin = end - std::min(count, end);
        const auto offset = View().substr(begin, end - begin).rfind(value);
        return offset == NotFound ? NotFound : begin + offset;
    }

    std::size_t String::LastIndexOf(char16_t value, std::size_t startIndex, std::size_t count) const noexcept
    {
        return LastIndexOf(std::u16string_view(&value, 1), startIndex, count);
    }

    std::u16string_view String::TrimView() const & noexcept
    {
        return TrimView(WhiteSpace);
    }

    std::u16string_view String::TrimStartView() const & noexcept
    {
        return TrimStartView(WhiteSpace);
    }

    std::u16string_view String::TrimEndView() const & noexcept
    {
        return TrimEndView(WhiteSpace);
    }

    std::u16string_view String::TrimView(std::u16string_view characters) const & noexcept
    {
        const auto start = View().find_first_not_of(characters);
        if (start == NotFound)
        {
            return View().substr(Length());
        }
        const auto end = View().find_last_not_of(characters);
        return View().substr(start, end - start + 1);
    }

    std::u16string_view String::TrimStartView(std::u16string_view characters) const & noexcept
    {
        const auto start = View().find_first_not_of(characters);
        return View().substr(start == NotFound ? Length() : start);
    }

    std::u16string_view String::TrimEndView(std::u16string_view characters) const & noexcept
    {
        const auto end = View().find_last_not_of(characters);
        return View().substr(0, end == NotFound ? 0 : end + 1);
    }

    String String::Trim() const
    {
        return String(TrimView());
    }

    String String::TrimStart() const
    {
        return String(TrimStartView());
    }

    String String::TrimEnd() const
    {
        return String(TrimEndView());
    }

    String String::Trim(std::u16string_view characters) const
    {
        return String(TrimView(characters));
    }

    String String::TrimStart(std::u16string_view characters) const
    {
        return String(TrimStartView(characters));
    }

    String String::TrimEnd(std::u16string_view characters) const
    {
        return String(TrimEndView(characters));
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

    std::vector<std::u16string_view> String::SplitView(char16_t separator, StringSplitOptions options) const &
    {
        return SplitViewsImpl(std::u16string_view(&separator, 1), false, options);
    }

    std::vector<std::u16string_view> String::SplitView(std::u16string_view separator, StringSplitOptions options) const &
    {
        if (separator.empty())
        {
            throw std::invalid_argument("separator must not be empty");
        }
        return SplitViewsImpl(separator, false, options);
    }

    std::vector<std::u16string_view> String::SplitAnyView(std::u16string_view separators, StringSplitOptions options) const &
    {
        return SplitViewsImpl(separators, true, options);
    }

    std::vector<String> String::SplitImpl(std::u16string_view separators, bool any, StringSplitOptions options) const
    {
        // Share splitting behavior without allocating an intermediate vector of borrowed views.
        std::vector<String> result;
        VisitSplit(View(), separators, any, options, [&](std::u16string_view entry)
        {
            result.emplace_back(entry);
        });
        return result;
    }

    std::vector<std::u16string_view> String::SplitViewsImpl(std::u16string_view separators, bool any, StringSplitOptions options) const
    {
        std::vector<std::u16string_view> result;
        VisitSplit(View(), separators, any, options, [&](std::u16string_view entry)
        {
            result.push_back(entry);
        });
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
