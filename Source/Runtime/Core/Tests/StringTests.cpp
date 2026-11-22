#include "String_.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <array>
#include <cassert>
#include <filesystem>
#include <list>
#include <ranges>
#include <span>
#include <type_traits>
#include <stdexcept>
#include <string>
#include <utility>

namespace
{
    struct Printable
    {
        libe::String ToString() const
        {
            return libe::String(u"printable");
        }
    };

    struct ThrowingPrintable
    {
        libe::String ToString() const
        {
            throw std::logic_error("ToString failure");
        }
    };

    template<typename T>
    concept CanBorrowSubstring = requires(T&& value)
    {
        std::forward<T>(value).SubstringView(0);
    };

    template<typename T>
    concept CanBorrowTrim = requires(T&& value)
    {
        std::forward<T>(value).TrimView(u'-');
    };

    template<typename T>
    concept CanBorrowSplit = requires(T&& value)
    {
        std::forward<T>(value).SplitView(u',');
    };

    static_assert(CanBorrowSubstring<const libe::String&>);
    static_assert(CanBorrowTrim<libe::String&>);
    static_assert(CanBorrowSplit<const libe::String&>);
    static_assert(!CanBorrowSubstring<libe::String>);
    static_assert(!CanBorrowTrim<const libe::String>);
    static_assert(!CanBorrowSplit<libe::String>);
}

#if defined(LIBE_TEST_SUITE)
int RunStringTests()
#else
int main()
#endif
{
    using libe::String;
    String empty;
    assert(empty.IsEmpty() && empty.Data()[0] == u'\0');
    std::u16string source = u"Hello";
    String value{std::u16string_view(source)};
    String copy = value;
    source[0] = u'X';
    assert(value.View() == u"Hello" && copy.Data() == value.Data());
    String moved = std::move(copy);
    assert(copy.IsEmpty() && moved == value);
    String unicode{u"A\U0001F600B"};
    assert(unicode.Length() == 4 && unicode.Substring(1, 2).Length() == 2);
    const char16_t embedded[] = {u'A', u'\0', u'B'};
    String binary{embedded, 3};
    assert(binary.Length() == 3 && binary.IndexOf(std::u16string_view(embedded + 1, 2)) == 1);
    assert(binary.Data()[3] == u'\0');
    assert(value.StartsWith(u"He") && value.EndsWith(u"lo") && value.Contains(u"ell"));
    assert(value.IndexOf(u"missing") == String::NotFound);
    assert((value + String{u"!"}).View() == u"Hello!");
    assert(String{u"a"} < String{u"b"});
    bool threw = false;
    try
    {
        (void)value.Substring(6);
    }
    catch (const std::out_of_range&)
    {
        threw = true;
    }
    assert(threw);
    assert(String::Format(u"{}: {:04}", value, 42).View() == u"Hello: 0042");
    assert(String::Format(u"{}", binary).View() == binary.View());
    const char16_t loneSurrogate[] = {0xd800};
    const String invalid{loneSurrogate, 1};
    assert(String::Format(u"{}", invalid).View() == invalid.View());
    bool badFormat = false;
    try
    {
        (void)String::Format(u"{", 42);
    }
    catch (const fmt::format_error&)
    {
        badFormat = true;
    }
    assert(badFormat);
    assert(value.Contains(u'e') && value.LastIndexOf(u'l') == 3);
    assert(value.IndexOfAny(u"zxol") == 2 && value.IsValidIndex(4) && !value.IsValidIndex(5));
    assert(value.CompareTo(moved) == 0 && value.Equals(moved));
    assert(value.Clone() == value && value.ToString() == value);
    assert(value.Transform([](char16_t ch)
    {
        return ch == u'l' ? u'x' : ch;
    }).View() == u"Hexxo");
    String spaced{u"\u3000 Hello \u00a0"};
    assert(spaced.Trim().View() == u"Hello");
    assert(String{u"--abc--"}.Trim(u"-").View() == u"abc");
    assert(String{u"--abc--"}.TrimStart(u"-").View() == u"abc--");
    assert(String{u"--abc--"}.TrimEnd(u"-").View() == u"--abc");
    assert(String{u"\u3000\t"}.IsWhiteSpace());
    assert(value.Replace(u"l", u"LL").View() == u"HeLLLLo");
    assert(value.Replace(u'l', u'x').View() == u"Hexxo");
    assert(value.Insert(5, u"!").View() == u"Hello!");
    assert(value.Remove(1, 2).View() == u"Hlo");
    assert(value.ReplaceAt(1, 99, u"i").View() == u"Hi");
    assert(value.Quotes().View() == u"\"Hello\"");
    const auto entries = String{u" a, ,b,"}.Split(u',', libe::StringSplitOptions::TrimEntries | libe::StringSplitOptions::RemoveEmptyEntries);
    assert(entries.size() == 2 && entries[0].View() == u"a" && entries[1].View() == u"b");
    const auto split = String{u"a::b::"}.Split(u"::");
    assert(split.size() == 3 && split[2].IsEmpty());
    assert(String{}.Split(u',').size() == 1);
    assert(String{u"a,b;c"}.SplitAny(u",;").size() == 3);
    assert(String::Join(u"/", entries).View() == u"a/b");
    assert(String::Concat(entries).View() == u"ab");
    assert((String{u'X', 3}.View() == u"XXX"));
    bool rejectedEmpty = false;
    try
    {
        (void)value.Replace(u"", u"x");
    }
    catch (const std::invalid_argument&)
    {
        rejectedEmpty = true;
    }
    assert(rejectedEmpty);
    bool rejectedIndex = false;
    try
    {
        (void)value.Remove(6);
    }
    catch (const std::out_of_range&)
    {
        rejectedIndex = true;
    }
    assert(rejectedIndex);

    // Bounded searches never escape their selected range or overflow large counts.
    const String repeated(u"abcabc");
    assert(repeated.IndexOf(u"bc", 0, 2) == String::NotFound);
    assert(repeated.IndexOf(u"bc", 1, 2) == 1);
    assert(repeated.IndexOf(u'a', 1, String::NotFound) == 3);
    assert(repeated.IndexOf(u"", repeated.Length(), 0) == repeated.Length());
    assert(repeated.IndexOf(u"", String::NotFound, 0) == String::NotFound);
    assert(repeated.Contains(u"bc", 3, 3) && !repeated.Contains(u'b', 2, 2));
    assert(repeated.IndexOfAny(u"bc", 2, 2) == 2);
    assert(repeated.IndexOfAny(u"bc", 3, 1) == String::NotFound);
    assert(repeated.LastIndexOf(u"bc", String::NotFound, 3) == 4);
    assert(repeated.LastIndexOf(u"bc", 4, 2) == String::NotFound);
    assert(repeated.LastIndexOf(u'a', 4, 2) == 3);
    assert(repeated.LastIndexOf(u'a', 4, 0) == String::NotFound);
    assert(repeated.LastIndexOf(u"", String::NotFound, 0) == repeated.Length());
    assert(empty.LastIndexOf(u'x', String::NotFound, String::NotFound) == String::NotFound);
    assert(binary.IndexOf(u'\0', 0, 3) == 1);
    assert(invalid.SubstringView(0)[0] == 0xd800);

    // Views borrow the original bytes, while owning operations copy their results.
    const String viewSource(u"  a, b, ,c,  ");
    const auto trimmed = viewSource.TrimView();
    assert(trimmed == u"a, b, ,c," && trimmed.data() == viewSource.Data() + 2);
    assert(viewSource.TrimStartView().data() == viewSource.Data() + 2);
    assert(viewSource.TrimEndView() == u"  a, b, ,c,");
    const auto views = viewSource.SplitView(u',', libe::StringSplitOptions::TrimEntries);
    const auto owned = viewSource.Split(u',', libe::StringSplitOptions::TrimEntries);
    assert(views.size() == 5 && views[0].data() == viewSource.Data() + 2);
    for (std::size_t index = 0; index < views.size(); ++index)
    {
        assert(views[index] == owned[index].View());
    }
    const auto nonempty = viewSource.SplitView(u',', libe::StringSplitOptions::TrimEntries
        | libe::StringSplitOptions::RemoveEmptyEntries);
    assert(nonempty.size() == 3 && nonempty[2] == u"c");
    const String delimiters(u"a::b::");
    const auto segments = delimiters.SplitView(u"::");
    assert(segments.size() == 3 && segments.back().empty());
    assert(empty.SplitView(u',').size() == 1);
    assert(empty.TrimView().empty());
    assert(viewSource.SubstringView(viewSource.Length()).empty());
    bool badViewIndex = false;
    try
    {
        (void)viewSource.SubstringView(viewSource.Length() + 1);
    }
    catch (const std::out_of_range&)
    {
        badViewIndex = true;
    }
    assert(badViewIndex);
    bool emptyViewSeparator = false;
    try
    {
        (void)viewSource.SplitView(u"");
    }
    catch (const std::invalid_argument&)
    {
        emptyViewSeparator = true;
    }
    assert(emptyViewSeparator);

    const std::array<char16_t, 2> characterSet
    {
        u'-', u'+'
    };
    const String decorated(u"-+abc+-");
    assert(decorated.Trim(characterSet).View() == u"abc");
    assert(decorated.TrimView(u'-', u'+') == u"abc");
    assert(decorated.TrimStart(u'-', u'+').View() == u"abc+-");
    assert(decorated.TrimEndView(characterSet) == u"-+abc");
    assert(decorated.IndexOfAny(characterSet, 2) == 5);
    auto filteredCharacters = characterSet | std::views::filter([](char16_t character)
    {
        return character == u'-';
    });
    assert(decorated.Trim(filteredCharacters).View() == u"+abc+");
    const String separated(u"a-b+c-");
    assert(separated.Split(characterSet).size() == 4);
    assert(separated.SplitView(characterSet).back().empty());
    assert(separated.SplitAnyView(u"-+").size() == 4);
    assert(separated.SplitAnyView(u"").size() == 1);

    // Convenience APIs preserve UTF-16 lengths and owning String semantics.
    String appended(u"ab");
    appended += appended;
    appended += u"c";
    assert(appended.View() == u"ababc");
    assert(String(u'X').View() == u"X");
    assert(value.Insert(0, u'!').View() == u"!Hello");
    assert(value.StartsWith(u'H') && value.EndsWith(u'o'));
    assert(!static_cast<bool>(empty) && static_cast<bool>(value));
    assert(static_cast<std::size_t>(binary) == 3);
    assert(static_cast<const char16_t*>(binary) == binary.Data());
    assert(static_cast<std::u16string>(binary).size() == 3);
    assert(value.size() == value.Length() && value.length() == value.Length());
    assert(value.c_str() == value.Data());
    assert(static_cast<std::filesystem::path>(String(u"folder/file.txt")).generic_u16string() == u"folder/file.txt");
    const std::list<std::u16string_view> parts
    {
        u"one", u"two", u"three"
    };
    assert(String::Concat(parts).View() == u"onetwothree");
    assert(String::Join(u"/", parts).View() == u"one/two/three");
    assert(String::Join(u"/", parts | std::views::take(2)).View() == u"one/two");
    assert(String::Concat(value, u"!", binary).Length() == value.Length() + 1 + binary.Length());
    assert(String::Join(u"/", value, u"world").View() == u"Hello/world");
    assert(String::Concat(u"abc").View() == u"abc");
    const std::array<String, 0> noParts;
    assert(String::Join(u"/", noParts).IsEmpty());
    assert(String::Format(u"{:>10}", Printable{}).View() == u" printable");
    assert(fmt::format(u"[{:>7}]", value) == u"[  Hello]");
    assert(fmt::format(u"{}", binary) == binary.View());
    bool propagatedToString = false;
    try
    {
        (void)String::Format(u"{}", ThrowingPrintable{});
    }
    catch (const std::logic_error&)
    {
        propagatedToString = true;
    }
    assert(propagatedToString);

    return 0;
}

