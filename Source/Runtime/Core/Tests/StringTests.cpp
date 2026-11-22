#include "String_.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <array>
#include <cassert>
#include <stdexcept>
#include <string>
#include <utility>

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

    return 0;
}

