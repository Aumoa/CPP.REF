#pragma once

#include <fmt/xchar.h>

#include <compare>
#include <cstddef>
#include <concepts>
#include <functional>
#include <memory>
#include <span>
#include <vector>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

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
    class String final
    {
    public:
        static constexpr std::size_t NotFound = std::u16string_view::npos;

        String() noexcept = default;
        explicit String(std::u16string_view value)
            : m_value(value.empty() ? nullptr : std::make_shared<const std::u16string>(value))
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

        [[nodiscard]] bool StartsWith(std::u16string_view value) const noexcept
        {
            return View().starts_with(value);
        }

        [[nodiscard]] bool EndsWith(std::u16string_view value) const noexcept
        {
            return View().ends_with(value);
        }

        // Throws std::out_of_range when startIndex is greater than Length().
        [[nodiscard]] String Substring(std::size_t startIndex, std::size_t length = NotFound) const
        {
            return String(View().substr(startIndex, length));
        }

        [[nodiscard]] String Trim() const;
        [[nodiscard]] String TrimStart() const;
        [[nodiscard]] String TrimEnd() const;
        [[nodiscard]] String Trim(std::u16string_view characters) const;
        [[nodiscard]] String TrimStart(std::u16string_view characters) const;
        [[nodiscard]] String TrimEnd(std::u16string_view characters) const;
        [[nodiscard]] bool IsWhiteSpace() const noexcept;

        [[nodiscard]] String Replace(std::u16string_view oldValue, std::u16string_view newValue) const;
        [[nodiscard]] String Replace(char16_t oldValue, char16_t newValue) const;
        [[nodiscard]] String ReplaceAt(std::size_t index, std::size_t length, std::u16string_view value) const;
        [[nodiscard]] String Insert(std::size_t index, std::u16string_view value) const;
        [[nodiscard]] String Remove(std::size_t index, std::size_t length = NotFound) const;
        [[nodiscard]] String Quotes(char16_t quote = u'"') const;

        [[nodiscard]] std::vector<String> Split(char16_t separator, StringSplitOptions options = StringSplitOptions::None) const;
        [[nodiscard]] std::vector<String> Split(std::u16string_view separator, StringSplitOptions options = StringSplitOptions::None) const;
        [[nodiscard]] std::vector<String> SplitAny(std::u16string_view separators, StringSplitOptions options = StringSplitOptions::None) const;

        template<typename... Args>
        [[nodiscard]] static String Format(std::u16string_view format, Args&&... args)
        {
            auto result = fmt::format(fmt::basic_string_view<char16_t>(format.data(), format.size()),
                FormatArgument(std::forward<Args>(args))...);
            return String(std::move(result), std::in_place);
        }

        [[nodiscard]] static String Concat(std::span<const String> values);
        [[nodiscard]] static String Join(std::u16string_view separator, std::span<const String> values);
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
        static decltype(auto) FormatArgument(T&& value) noexcept
        {
            return std::forward<T>(value);
        }

        [[nodiscard]] std::vector<String> SplitImpl(std::u16string_view separators, bool any, StringSplitOptions options) const;

        String(std::u16string&& value, std::in_place_t)
            : m_value(value.empty() ? nullptr : std::make_shared<const std::u16string>(std::move(value)))
        {
        }

        std::shared_ptr<const std::u16string> m_value;
    };
}

