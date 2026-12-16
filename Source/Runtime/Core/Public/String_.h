#pragma once

#include "NativeGameApi.h"
#include "TextMacros.h"

// Keep engine diagnostics out of external headers parsed through String.
#pragma push_macro("check")
#pragma push_macro("ensure")
#undef check
#undef ensure
#include <fmt/xchar.h>

#include <array>
#include <compare>
#include <cstddef>
#include <concepts>
#include <filesystem>
#include <functional>
#include <memory>
#include <ranges>
#include <span>
#include <vector>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#pragma pop_macro("ensure")
#pragma pop_macro("check")

namespace libe
{
    enum class StringSplitOptions
    {
        None = 0,
        RemoveEmptyEntries = 1,
        TrimEntries = 2,
    };

    [[nodiscard]] constexpr StringSplitOptions operator|(StringSplitOptions left, StringSplitOptions right) noexcept
    {
        return static_cast<StringSplitOptions>(static_cast<int>(left) | static_cast<int>(right));
    }

    // An immutable, shared UTF-16 code-unit sequence. Embedded nulls are preserved.
    LIBE_BEGIN_HOST_API
    class CORE_API String final
    {
    public:
        static constexpr std::size_t NotFound = std::u16string_view::npos;

        String() noexcept = default;
        explicit String(std::u16string_view value)
            : m_value(value.empty() ? nullptr : std::make_shared<const std::u16string>(value))
        {
        }

        explicit String(char16_t value)
            : String(value, 1)
        {
        }

        String(char16_t value, std::size_t count)
            : String(std::u16string(count, value), std::in_place)
        {
        }

        String(const char16_t* value, std::size_t length)
            : String(std::u16string_view(value, length))
        {
        }

        String(const String&) noexcept = default;
        String& operator=(const String&) noexcept = default;
        String(String&&) noexcept = default;
        String& operator=(String&&) noexcept = default;

        [[nodiscard]] std::u16string_view View() const noexcept
        {
            return m_value ? std::u16string_view(*m_value) : std::u16string_view(u"");
        }

        // The view borrows storage and must not outlive all owning copies.
        [[nodiscard]] operator std::u16string_view() const noexcept
        {
            return View();
        }

        [[nodiscard]] const char16_t* Data() const noexcept
        {
            return m_value ? m_value->c_str() : u"";
        }

        [[nodiscard]] std::size_t Length() const noexcept
        {
            return View().size();
        }

        [[nodiscard]] bool IsEmpty() const noexcept
        {
            return View().empty();
        }

        [[nodiscard]] char16_t operator[](std::size_t index) const noexcept
        {
            return View()[index];
        }

        [[nodiscard]] bool operator==(const String& other) const noexcept
        {
            return View() == other.View();
        }

        [[nodiscard]] std::strong_ordering operator<=>(const String& other) const noexcept
        {
            return View() <=> other.View();
        }

        [[nodiscard]] String operator+(const String& other) const
        {
            std::u16string result(View());
            result.append(other.View());
            return String(std::move(result), std::in_place);
        }

        String& operator+=(std::u16string_view other)
        {
            std::u16string result(View());
            result.append(other);
            *this = String(std::move(result), std::in_place);
            return *this;
        }

        [[nodiscard]] explicit operator std::u16string() const
        {
            return std::u16string(View());
        }

        [[nodiscard]] explicit operator std::filesystem::path() const
        {
            return std::filesystem::path(View());
        }

        [[nodiscard]] explicit operator const char16_t*() const noexcept
        {
            return Data();
        }

        [[nodiscard]] explicit operator std::size_t() const noexcept
        {
            return Length();
        }

        [[nodiscard]] explicit operator bool() const noexcept
        {
            return !IsEmpty();
        }

        [[nodiscard]] std::size_t size() const noexcept
        {
            return Length();
        }

        [[nodiscard]] std::size_t length() const noexcept
        {
            return Length();
        }

        [[nodiscard]] const char16_t* c_str() const noexcept
        {
            return Data();
        }

        [[nodiscard]] bool IsValidIndex(std::size_t index) const noexcept
        {
            return index < Length();
        }

        [[nodiscard]] bool Equals(const String& other) const noexcept
        {
            return *this == other;
        }

        [[nodiscard]] std::strong_ordering CompareTo(const String& other) const noexcept
        {
            return *this <=> other;
        }

        [[nodiscard]] const char16_t* begin() const noexcept
        {
            return Data();
        }

        [[nodiscard]] const char16_t* end() const noexcept
        {
            return Data() + Length();
        }

        [[nodiscard]] String ToString() const noexcept
        {
            return *this;
        }

        [[nodiscard]] String Clone() const
        {
            return String(View());
        }

        template<typename Operation>
            requires std::convertible_to<std::invoke_result_t<Operation&, char16_t>, char16_t>
        [[nodiscard]] String Transform(Operation operation) const
        {
            std::u16string result;
            result.reserve(Length());
            for (char16_t value : View())
            {
                result.push_back(static_cast<char16_t>(std::invoke(operation, value)));
            }
            return String(std::move(result), std::in_place);
        }

        [[nodiscard]] bool Contains(char16_t value) const noexcept
        {
            return View().find(value) != NotFound;
        }

        [[nodiscard]] bool Contains(std::u16string_view value) const noexcept
        {
            return View().find(value) != NotFound;
        }

        [[nodiscard]] std::size_t IndexOf(std::u16string_view value, std::size_t startIndex = 0) const noexcept
        {
            return View().find(value, startIndex);
        }

        [[nodiscard]] std::size_t IndexOf(char16_t value, std::size_t startIndex = 0) const noexcept
        {
            return View().find(value, startIndex);
        }

        [[nodiscard]] std::size_t LastIndexOf(std::u16string_view value, std::size_t startIndex = NotFound) const noexcept
        {
            return View().rfind(value, startIndex);
        }

        [[nodiscard]] std::size_t LastIndexOf(char16_t value, std::size_t startIndex = NotFound) const noexcept
        {
            return View().rfind(value, startIndex);
        }

        [[nodiscard]] std::size_t IndexOfAny(std::u16string_view values, std::size_t startIndex = 0) const noexcept
        {
            return View().find_first_of(values, startIndex);
        }

        // Forward ranges are [startIndex, startIndex + count), clamped to Length().
        [[nodiscard]] bool Contains(std::u16string_view value, std::size_t startIndex, std::size_t count = NotFound) const noexcept;
        [[nodiscard]] bool Contains(char16_t value, std::size_t startIndex, std::size_t count = NotFound) const noexcept;
        [[nodiscard]] std::size_t IndexOf(std::u16string_view value, std::size_t startIndex, std::size_t count) const noexcept;
        [[nodiscard]] std::size_t IndexOf(char16_t value, std::size_t startIndex, std::size_t count) const noexcept;
        [[nodiscard]] std::size_t IndexOfAny(std::u16string_view values, std::size_t startIndex, std::size_t count) const noexcept;

        // Reverse ranges end at startIndex (inclusive) and extend count units backward.
        [[nodiscard]] std::size_t LastIndexOf(std::u16string_view value, std::size_t startIndex, std::size_t count) const noexcept;
        [[nodiscard]] std::size_t LastIndexOf(char16_t value, std::size_t startIndex, std::size_t count) const noexcept;

        template<std::ranges::input_range Characters>
            requires std::convertible_to<std::ranges::range_reference_t<Characters>, char16_t>
                && (!std::convertible_to<const Characters&, std::u16string_view>)
        [[nodiscard]] std::size_t IndexOfAny(Characters&& values, std::size_t startIndex = 0,
            std::size_t count = NotFound) const
        {
            const auto characters = CollectCharacters(std::forward<Characters>(values));
            return IndexOfAny(characters, startIndex, count);
        }

        [[nodiscard]] bool StartsWith(std::u16string_view value) const noexcept
        {
            return View().starts_with(value);
        }

        [[nodiscard]] bool EndsWith(std::u16string_view value) const noexcept
        {
            return View().ends_with(value);
        }

        [[nodiscard]] bool StartsWith(char16_t value) const noexcept
        {
            return View().starts_with(value);
        }

        [[nodiscard]] bool EndsWith(char16_t value) const noexcept
        {
            return View().ends_with(value);
        }

        // Throws std::out_of_range when startIndex is greater than Length().
        [[nodiscard]] String Substring(std::size_t startIndex, std::size_t length = NotFound) const
        {
            return String(View().substr(startIndex, length));
        }

        // Borrowed views require a live owner. Reject temporary owners at the call site.
        [[nodiscard]] std::u16string_view SubstringView(std::size_t startIndex, std::size_t length = NotFound) const &
        {
            return View().substr(startIndex, length);
        }

        std::u16string_view SubstringView(std::size_t, std::size_t = NotFound) const && = delete;

        [[nodiscard]] std::u16string_view TrimView() const & noexcept;
        [[nodiscard]] std::u16string_view TrimStartView() const & noexcept;
        [[nodiscard]] std::u16string_view TrimEndView() const & noexcept;
        [[nodiscard]] std::u16string_view TrimView(std::u16string_view characters) const & noexcept;
        [[nodiscard]] std::u16string_view TrimStartView(std::u16string_view characters) const & noexcept;
        [[nodiscard]] std::u16string_view TrimEndView(std::u16string_view characters) const & noexcept;

        template<typename... Args>
        std::u16string_view TrimView(Args&&...) const && = delete;
        template<typename... Args>
        std::u16string_view TrimStartView(Args&&...) const && = delete;
        template<typename... Args>
        std::u16string_view TrimEndView(Args&&...) const && = delete;

        [[nodiscard]] String Trim() const;
        [[nodiscard]] String TrimStart() const;
        [[nodiscard]] String TrimEnd() const;
        [[nodiscard]] String Trim(std::u16string_view characters) const;
        [[nodiscard]] String TrimStart(std::u16string_view characters) const;
        [[nodiscard]] String TrimEnd(std::u16string_view characters) const;
        [[nodiscard]] bool IsWhiteSpace() const noexcept;

        template<std::ranges::input_range Characters>
            requires std::convertible_to<std::ranges::range_reference_t<Characters>, char16_t>
                && (!std::convertible_to<const Characters&, std::u16string_view>)
        [[nodiscard]] String Trim(Characters&& values) const
        {
            const auto characters = CollectCharacters(std::forward<Characters>(values));
            return Trim(std::u16string_view(characters));
        }

        template<std::same_as<char16_t>... Characters>
        [[nodiscard]] String Trim(char16_t first, Characters... rest) const
        {
            const std::array characters
            {
                first, rest...
            };
            return Trim(std::u16string_view(characters.data(), characters.size()));
        }

        template<std::ranges::input_range Characters>
            requires std::convertible_to<std::ranges::range_reference_t<Characters>, char16_t>
                && (!std::convertible_to<const Characters&, std::u16string_view>)
        [[nodiscard]] String TrimStart(Characters&& values) const
        {
            const auto characters = CollectCharacters(std::forward<Characters>(values));
            return TrimStart(std::u16string_view(characters));
        }

        template<std::same_as<char16_t>... Characters>
        [[nodiscard]] String TrimStart(char16_t first, Characters... rest) const
        {
            const std::array characters
            {
                first, rest...
            };
            return TrimStart(std::u16string_view(characters.data(), characters.size()));
        }

        template<std::ranges::input_range Characters>
            requires std::convertible_to<std::ranges::range_reference_t<Characters>, char16_t>
                && (!std::convertible_to<const Characters&, std::u16string_view>)
        [[nodiscard]] String TrimEnd(Characters&& values) const
        {
            const auto characters = CollectCharacters(std::forward<Characters>(values));
            return TrimEnd(std::u16string_view(characters));
        }

        template<std::same_as<char16_t>... Characters>
        [[nodiscard]] String TrimEnd(char16_t first, Characters... rest) const
        {
            const std::array characters
            {
                first, rest...
            };
            return TrimEnd(std::u16string_view(characters.data(), characters.size()));
        }

        template<std::ranges::input_range Characters>
            requires std::convertible_to<std::ranges::range_reference_t<Characters>, char16_t>
                && (!std::convertible_to<const Characters&, std::u16string_view>)
        [[nodiscard]] std::u16string_view TrimView(Characters&& values) const &
        {
            const auto characters = CollectCharacters(std::forward<Characters>(values));
            return TrimView(std::u16string_view(characters));
        }

        template<std::same_as<char16_t>... Characters>
        [[nodiscard]] std::u16string_view TrimView(char16_t first, Characters... rest) const &
        {
            const std::array characters
            {
                first, rest...
            };
            return TrimView(std::u16string_view(characters.data(), characters.size()));
        }

        template<std::ranges::input_range Characters>
            requires std::convertible_to<std::ranges::range_reference_t<Characters>, char16_t>
                && (!std::convertible_to<const Characters&, std::u16string_view>)
        [[nodiscard]] std::u16string_view TrimStartView(Characters&& values) const &
        {
            const auto characters = CollectCharacters(std::forward<Characters>(values));
            return TrimStartView(std::u16string_view(characters));
        }

        template<std::same_as<char16_t>... Characters>
        [[nodiscard]] std::u16string_view TrimStartView(char16_t first, Characters... rest) const &
        {
            const std::array characters
            {
                first, rest...
            };
            return TrimStartView(std::u16string_view(characters.data(), characters.size()));
        }

        template<std::ranges::input_range Characters>
            requires std::convertible_to<std::ranges::range_reference_t<Characters>, char16_t>
                && (!std::convertible_to<const Characters&, std::u16string_view>)
        [[nodiscard]] std::u16string_view TrimEndView(Characters&& values) const &
        {
            const auto characters = CollectCharacters(std::forward<Characters>(values));
            return TrimEndView(std::u16string_view(characters));
        }

        template<std::same_as<char16_t>... Characters>
        [[nodiscard]] std::u16string_view TrimEndView(char16_t first, Characters... rest) const &
        {
            const std::array characters
            {
                first, rest...
            };
            return TrimEndView(std::u16string_view(characters.data(), characters.size()));
        }


        [[nodiscard]] String Replace(std::u16string_view oldValue, std::u16string_view newValue) const;
        [[nodiscard]] String Replace(char16_t oldValue, char16_t newValue) const;
        [[nodiscard]] String ReplaceAt(std::size_t index, std::size_t length, std::u16string_view value) const;
        [[nodiscard]] String Insert(std::size_t index, std::u16string_view value) const;
        [[nodiscard]] String Insert(std::size_t index, char16_t value) const
        {
            return Insert(index, std::u16string_view(&value, 1));
        }

        [[nodiscard]] String Remove(std::size_t index, std::size_t length = NotFound) const;
        [[nodiscard]] String Quotes(char16_t quote = u'"') const;

        [[nodiscard]] std::vector<String> Split(char16_t separator, StringSplitOptions options = StringSplitOptions::None) const;
        [[nodiscard]] std::vector<String> Split(std::u16string_view separator, StringSplitOptions options = StringSplitOptions::None) const;
        [[nodiscard]] std::vector<String> SplitAny(std::u16string_view separators, StringSplitOptions options = StringSplitOptions::None) const;

        [[nodiscard]] std::vector<std::u16string_view> SplitView(char16_t separator, StringSplitOptions options = StringSplitOptions::None) const &;
        [[nodiscard]] std::vector<std::u16string_view> SplitView(std::u16string_view separator, StringSplitOptions options = StringSplitOptions::None) const &;
        [[nodiscard]] std::vector<std::u16string_view> SplitAnyView(std::u16string_view separators, StringSplitOptions options = StringSplitOptions::None) const &;

        template<typename... Args>
        std::vector<std::u16string_view> SplitView(Args&&...) const && = delete;
        template<typename... Args>
        std::vector<std::u16string_view> SplitAnyView(Args&&...) const && = delete;

        template<std::ranges::input_range Characters>
            requires std::convertible_to<std::ranges::range_reference_t<Characters>, char16_t>
                && (!std::convertible_to<const Characters&, std::u16string_view>)
        [[nodiscard]] std::vector<String> Split(Characters&& separators, StringSplitOptions options = StringSplitOptions::None) const
        {
            const auto characters = CollectCharacters(std::forward<Characters>(separators));
            return SplitAny(characters, options);
        }

        template<std::ranges::input_range Characters>
            requires std::convertible_to<std::ranges::range_reference_t<Characters>, char16_t>
                && (!std::convertible_to<const Characters&, std::u16string_view>)
        [[nodiscard]] std::vector<std::u16string_view> SplitView(Characters&& separators, StringSplitOptions options = StringSplitOptions::None) const &
        {
            const auto characters = CollectCharacters(std::forward<Characters>(separators));
            return SplitAnyView(characters, options);
        }

        template<typename... Args>
        [[nodiscard]] static String Format(std::u16string_view format, Args&&... args)
        {
            auto result = fmt::format(fmt::basic_string_view<char16_t>(format.data(), format.size()),
                FormatArgument(std::forward<Args>(args))...);
            return String(std::move(result), std::in_place);
        }

        [[nodiscard]] static String Concat(std::span<const String> values);
        [[nodiscard]] static String Join(std::u16string_view separator, std::span<const String> values);
        template<std::ranges::input_range Strings>
            requires std::convertible_to<std::ranges::range_reference_t<Strings>, std::u16string_view>
        [[nodiscard]] static String Concat(Strings&& values)
        {
            return Join(u"", std::forward<Strings>(values));
        }

        template<std::ranges::input_range Strings>
            requires std::convertible_to<std::ranges::range_reference_t<Strings>, std::u16string_view>
        [[nodiscard]] static String Join(std::u16string_view separator, Strings&& values)
        {
            std::u16string result;
            bool first = true;
            for (auto&& value : values)
            {
                if (!first)
                {
                    result.append(separator);
                }
                result.append(std::u16string_view(value));
                first = false;
            }
            return String(std::move(result), std::in_place);
        }

        template<typename... Strings>
            requires (sizeof...(Strings) > 0)
                && (std::convertible_to<const Strings&, std::u16string_view> && ...)
        [[nodiscard]] static String Concat(const Strings&... values)
        {
            return Join(u"", values...);
        }

        template<typename... Strings>
            requires (sizeof...(Strings) > 0)
                && (std::convertible_to<const Strings&, std::u16string_view> && ...)
        [[nodiscard]] static String Join(std::u16string_view separator, const Strings&... values)
        {
            const std::array<std::u16string_view, sizeof...(Strings)> views
            {
                values...
            };
            return Join(separator, std::span<const std::u16string_view>(views));
        }

        [[nodiscard]] static String GetEmpty() noexcept
        {
            return String();
        }

    private:
        static std::u16string_view FormatArgument(const String& value) noexcept
        {
            return value.View();
        }

        template<typename T>
            requires (!std::same_as<std::remove_cvref_t<T>, String>)
        static decltype(auto) FormatArgument(T&& value)
        {
            if constexpr (!fmt::is_formattable<std::remove_cvref_t<T>, char16_t>::value
                && requires { String(value.ToString()); })
            {
                return String(value.ToString());
            }
            else
            {
                return std::forward<T>(value);
            }
        }

        template<std::ranges::input_range Characters>
        static std::u16string CollectCharacters(Characters&& values)
        {
            std::u16string result;
            for (char16_t value : values)
            {
                result.push_back(value);
            }
            return result;
        }

        [[nodiscard]] std::vector<std::u16string_view> SplitViewsImpl(std::u16string_view separators,
            bool any, StringSplitOptions options) const;

        [[nodiscard]] std::vector<String> SplitImpl(std::u16string_view separators, bool any, StringSplitOptions options) const;

        String(std::u16string&& value, std::in_place_t)
            : m_value(value.empty() ? nullptr : std::make_shared<const std::u16string>(std::move(value)))
        {
        }

        friend class Archive;
        std::shared_ptr<const std::u16string> m_value;
    };
    LIBE_END_HOST_API
}

// Support direct UTF-16 {fmt} calls without extending unrelated formatter types.
template<>
struct fmt::formatter<libe::String, char16_t> : fmt::formatter<std::u16string_view, char16_t>
{
    template<typename FormatContext>
    auto format(const libe::String& value, FormatContext& context) const
    {
        return fmt::formatter<std::u16string_view, char16_t>::format(value.View(), context);
    }
};
