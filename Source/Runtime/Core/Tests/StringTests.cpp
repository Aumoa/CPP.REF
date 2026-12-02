#if !defined(LIBE_TEST_SUITE)
#include "AssertionMacros.h"
#endif
#include "PlatformDefines.h"
#include "String_.h"
#include "MemoryArchive.h"
#include <array>
#include <stdexcept>
#include <filesystem>
#include <list>
#include <ranges>
#include <span>
#include <type_traits>
#include <stdexcept>
#include <string>
#include <utility>

#if PLATFORM_WINDOWS
#pragma push_macro("TEXT")
#undef TEXT
#include <Windows.h>
static_assert(sizeof(TEXT("SDK")[0]) == sizeof(wchar_t));
#pragma pop_macro("TEXT")
#endif

namespace
{
    struct Printable
    {
        libe::String ToString() const
        {
            return TEXT("printable");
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

namespace
{
    void Require(bool condition)
    {
        if (!condition)
        {
            throw std::runtime_error("Test assertion failed.");
        }
    }
}

#if defined(LIBE_TEST_SUITE)
int RunStringTests()
#else
int main()
#endif
{
    static_assert(PLATFORM_WINDOWS + PLATFORM_LINUX + PLATFORM_MACOS + PLATFORM_IOS + PLATFORM_ANDROID == 1);
    static_assert(LIBE_EDITOR == 0 || LIBE_EDITOR == 1);
    int evaluations = 0;
    check(++evaluations == 1);
    Require(evaluations == DO_CHECK);
    Require(ensure(++evaluations > 0));
    Require(!ensure(++evaluations < 0));
    Require(evaluations == DO_CHECK + 2);

    using libe::String;
    Require(TEXT("").IsEmpty());
    Require(TEXT("한글\U0001F600").Length() == 4);
    const auto literal = TEXT("A\0B");
    Require(literal.Length() == 3 && literal[1] == u'\0' && literal[2] == u'B');
    Require(TEXT("joined" " literal").View() == u"joined literal");
    Require(TEXT(R"(raw\text)").View() == u"raw\\text");

    {
        libe::MemoryWriter writer;
        uint32_t number = 0x12345678;
        float scalar = std::bit_cast<float>(uint32_t(0x80000000));
        bool flag = true;
        const char16_t units[] =
        {
            u'A', u'\0', static_cast<char16_t>(0xd800),
        };
        String text(units, 3);
        writer << number << scalar << flag << text;
        const auto bytes = writer.GetData();
        Require(bytes[0] == std::byte(0x78) && bytes[3] == std::byte(0x12) && bytes.back() == std::byte(0xd8));

        libe::MemoryReader reader(bytes);
        uint32_t loaded = 0;
        float loadedScalar = 1;
        bool loadedFlag = false;
        String loadedText;
        reader << loaded << loadedScalar << loadedFlag << loadedText;
        Require(loaded == number && std::bit_cast<uint32_t>(loadedScalar) == 0x80000000 &&
            loadedFlag && loadedText == text && reader.GetRemainingBytes() == 0);

        libe::MemoryReader truncated(bytes.first(bytes.size() - 1));
        loadedText = TEXT("unchanged");
        bool rejected = false;
        try
        {
            truncated << loaded << loadedScalar << loadedFlag << loadedText;
        }
        catch (const std::runtime_error&)
        {
            rejected = true;
        }
        Require(rejected && loadedText == TEXT("unchanged"));

        libe::MemoryReader limited(bytes, libe::ArchiveOptions
        {
            .MaxStringCodeUnits = 2,
        });
        rejected = false;
        try
        {
            limited << loaded << loadedScalar << loadedFlag << loadedText;
        }
        catch (const std::runtime_error&)
        {
            rejected = true;
        }
        Require(rejected && loadedText == TEXT("unchanged"));
    }
    String empty;
    Require(empty.IsEmpty() && empty.Data()[0] == u'\0');
    std::u16string source = u"Hello";
    String value{std::u16string_view(source)};
    String copy = value;
    source[0] = u'X';
    Require(value.View() == u"Hello" && copy.Data() == value.Data());
    String moved = std::move(copy);
    Require(copy.IsEmpty() && moved == value);
    String unicode{u"A\U0001F600B"};
    Require(unicode.Length() == 4 && unicode.Substring(1, 2).Length() == 2);
    const char16_t embedded[] = {u'A', u'\0', u'B'};
    String binary{embedded, 3};
    Require(binary.Length() == 3 && binary.IndexOf(std::u16string_view(embedded + 1, 2)) == 1);
    Require(binary.Data()[3] == u'\0');
    Require(value.StartsWith(u"He") && value.EndsWith(u"lo") && value.Contains(u"ell"));
    Require(value.IndexOf(u"missing") == String::NotFound);
    Require((value + String{u"!"}).View() == u"Hello!");
    Require(String{u"a"} < String{u"b"});
    bool threw = false;
    try
    {
        (void)value.Substring(6);
    }
    catch (const std::out_of_range&)
    {
        threw = true;
    }
    Require(threw);
    Require(String::Format(u"{}: {:04}", value, 42).View() == u"Hello: 0042");
    Require(String::Format(u"{}", binary).View() == binary.View());
    const char16_t loneSurrogate[] = {0xd800};
    const String invalid{loneSurrogate, 1};
    Require(String::Format(u"{}", invalid).View() == invalid.View());
    bool badFormat = false;
    try
    {
        (void)String::Format(u"{", 42);
    }
    catch (const std::runtime_error&)
    {
        badFormat = true;
    }
    Require(badFormat);
    Require(value.Contains(u'e') && value.LastIndexOf(u'l') == 3);
    Require(value.IndexOfAny(u"zxol") == 2 && value.IsValidIndex(4) && !value.IsValidIndex(5));
    Require(value.CompareTo(moved) == 0 && value.Equals(moved));
    Require(value.Clone() == value && value.ToString() == value);
    Require(value.Transform([](char16_t ch)
    {
        return ch == u'l' ? u'x' : ch;
    }).View() == u"Hexxo");
    String spaced{u"\u3000 Hello \u00a0"};
    Require(spaced.Trim().View() == u"Hello");
    Require(String{u"--abc--"}.Trim(u"-").View() == u"abc");
    Require(String{u"--abc--"}.TrimStart(u"-").View() == u"abc--");
    Require(String{u"--abc--"}.TrimEnd(u"-").View() == u"--abc");
    Require(String{u"\u3000\t"}.IsWhiteSpace());
    Require(value.Replace(u"l", u"LL").View() == u"HeLLLLo");
    Require(value.Replace(u'l', u'x').View() == u"Hexxo");
    Require(value.Insert(5, u"!").View() == u"Hello!");
    Require(value.Remove(1, 2).View() == u"Hlo");
    Require(value.ReplaceAt(1, 99, u"i").View() == u"Hi");
    Require(value.Quotes().View() == u"\"Hello\"");
    const auto entries = String{u" a, ,b,"}.Split(u',', libe::StringSplitOptions::TrimEntries | libe::StringSplitOptions::RemoveEmptyEntries);
    Require(entries.size() == 2 && entries[0].View() == u"a" && entries[1].View() == u"b");
    const auto split = String{u"a::b::"}.Split(u"::");
    Require(split.size() == 3 && split[2].IsEmpty());
    Require(String{}.Split(u',').size() == 1);
    Require(String{u"a,b;c"}.SplitAny(u",;").size() == 3);
    Require(String::Join(u"/", entries).View() == u"a/b");
    Require(String::Concat(entries).View() == u"ab");
    Require((String{u'X', 3}.View() == u"XXX"));
    bool rejectedEmpty = false;
    try
    {
        (void)value.Replace(u"", u"x");
    }
    catch (const std::invalid_argument&)
    {
        rejectedEmpty = true;
    }
    Require(rejectedEmpty);
    bool rejectedIndex = false;
    try
    {
        (void)value.Remove(6);
    }
    catch (const std::out_of_range&)
    {
        rejectedIndex = true;
    }
    Require(rejectedIndex);

    // Bounded searches never escape their selected range or overflow large counts.
    const String repeated(u"abcabc");
    Require(repeated.IndexOf(u"bc", 0, 2) == String::NotFound);
    Require(repeated.IndexOf(u"bc", 1, 2) == 1);
    Require(repeated.IndexOf(u'a', 1, String::NotFound) == 3);
    Require(repeated.IndexOf(u"", repeated.Length(), 0) == repeated.Length());
    Require(repeated.IndexOf(u"", String::NotFound, 0) == String::NotFound);
    Require(repeated.Contains(u"bc", 3, 3) && !repeated.Contains(u'b', 2, 2));
    Require(repeated.IndexOfAny(u"bc", 2, 2) == 2);
    Require(repeated.IndexOfAny(u"bc", 3, 1) == String::NotFound);
    Require(repeated.LastIndexOf(u"bc", String::NotFound, 3) == 4);
    Require(repeated.LastIndexOf(u"bc", 4, 2) == String::NotFound);
    Require(repeated.LastIndexOf(u'a', 4, 2) == 3);
    Require(repeated.LastIndexOf(u'a', 4, 0) == String::NotFound);
    Require(repeated.LastIndexOf(u"", String::NotFound, 0) == repeated.Length());
    Require(empty.LastIndexOf(u'x', String::NotFound, String::NotFound) == String::NotFound);
    Require(binary.IndexOf(u'\0', 0, 3) == 1);
    Require(invalid.SubstringView(0)[0] == 0xd800);

    // Views borrow the original bytes, while owning operations copy their results.
    const String viewSource(u"  a, b, ,c,  ");
    const auto trimmed = viewSource.TrimView();
    Require(trimmed == u"a, b, ,c," && trimmed.data() == viewSource.Data() + 2);
    Require(viewSource.TrimStartView().data() == viewSource.Data() + 2);
    Require(viewSource.TrimEndView() == u"  a, b, ,c,");
    const auto views = viewSource.SplitView(u',', libe::StringSplitOptions::TrimEntries);
    const auto owned = viewSource.Split(u',', libe::StringSplitOptions::TrimEntries);
    Require(views.size() == 5 && views[0].data() == viewSource.Data() + 2);
    for (std::size_t index = 0; index < views.size(); ++index)
    {
        Require(views[index] == owned[index].View());
    }
    const auto nonempty = viewSource.SplitView(u',', libe::StringSplitOptions::TrimEntries
        | libe::StringSplitOptions::RemoveEmptyEntries);
    Require(nonempty.size() == 3 && nonempty[2] == u"c");
    const String delimiters(u"a::b::");
    const auto segments = delimiters.SplitView(u"::");
    Require(segments.size() == 3 && segments.back().empty());
    Require(empty.SplitView(u',').size() == 1);
    Require(empty.TrimView().empty());
    Require(viewSource.SubstringView(viewSource.Length()).empty());
    bool badViewIndex = false;
    try
    {
        (void)viewSource.SubstringView(viewSource.Length() + 1);
    }
    catch (const std::out_of_range&)
    {
        badViewIndex = true;
    }
    Require(badViewIndex);
    bool emptyViewSeparator = false;
    try
    {
        (void)viewSource.SplitView(u"");
    }
    catch (const std::invalid_argument&)
    {
        emptyViewSeparator = true;
    }
    Require(emptyViewSeparator);

    const std::array<char16_t, 2> characterSet
    {
        u'-', u'+'
    };
    const String decorated(u"-+abc+-");
    Require(decorated.Trim(characterSet).View() == u"abc");
    Require(decorated.TrimView(u'-', u'+') == u"abc");
    Require(decorated.TrimStart(u'-', u'+').View() == u"abc+-");
    Require(decorated.TrimEndView(characterSet) == u"-+abc");
    Require(decorated.IndexOfAny(characterSet, 2) == 5);
    auto filteredCharacters = characterSet | std::views::filter([](char16_t character)
    {
        return character == u'-';
    });
    Require(decorated.Trim(filteredCharacters).View() == u"+abc+");
    const String separated(u"a-b+c-");
    Require(separated.Split(characterSet).size() == 4);
    Require(separated.SplitView(characterSet).back().empty());
    Require(separated.SplitAnyView(u"-+").size() == 4);
    Require(separated.SplitAnyView(u"").size() == 1);

    // Convenience APIs preserve UTF-16 lengths and owning String semantics.
    String appended(u"ab");
    appended += appended;
    appended += u"c";
    Require(appended.View() == u"ababc");
    Require(String(u'X').View() == u"X");
    Require(value.Insert(0, u'!').View() == u"!Hello");
    Require(value.StartsWith(u'H') && value.EndsWith(u'o'));
    Require(!static_cast<bool>(empty) && static_cast<bool>(value));
    Require(static_cast<std::size_t>(binary) == 3);
    Require(static_cast<const char16_t*>(binary) == binary.Data());
    Require(static_cast<std::u16string>(binary).size() == 3);
    Require(value.size() == value.Length() && value.length() == value.Length());
    Require(value.c_str() == value.Data());
    Require(static_cast<std::filesystem::path>(String(u"folder/file.txt")).generic_u16string() == u"folder/file.txt");
    const std::list<std::u16string_view> parts
    {
        u"one", u"two", u"three"
    };
    Require(String::Concat(parts).View() == u"onetwothree");
    Require(String::Join(u"/", parts).View() == u"one/two/three");
    Require(String::Join(u"/", parts | std::views::take(2)).View() == u"one/two");
    Require(String::Concat(value, u"!", binary).Length() == value.Length() + 1 + binary.Length());
    Require(String::Join(u"/", value, u"world").View() == u"Hello/world");
    Require(String::Concat(u"abc").View() == u"abc");
    const std::array<String, 0> noParts;
    Require(String::Join(u"/", noParts).IsEmpty());
    Require(String::Format(u"{:>10}", Printable{}).View() == u" printable");
    Require(String::Format(u"[{:>7}]", value).View() == u"[  Hello]");
    bool propagatedToString = false;
    try
    {
        (void)String::Format(u"{}", ThrowingPrintable{});
    }
    catch (const std::logic_error&)
    {
        propagatedToString = true;
    }
    Require(propagatedToString);

    return 0;
}

