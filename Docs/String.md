# String

`libe::String` (included via `"String_.h"` to avoid collision with the C `<string.h>` on Windows) is the default owning engine string and an immutable, owning UTF-16 code-unit sequence. It adapts the reference project's shared immutable string model without its platform-dependent `wchar_t` and codepage conversions. Copies share immutable storage; constructing from a view copies its contents, and a moved-from string is empty. Empty strings do not allocate.

`Length`, indexing, searching, and substring offsets count `char16_t` code units, as with C# `string`. Supplementary Unicode characters occupy two units. Embedded nulls and unpaired surrogates are preserved; this type does not validate or normalize Unicode. Comparisons and searches are ordinal, case-sensitive code-unit operations. `Substring` throws `std::out_of_range` for a start beyond the end and clamps its length to the remaining units.

Use `TEXT("literal")` to construct an owning `String` from a UTF-16 literal.
Include `"String_.h"` as usual. The macro prefixes the literal with `u` and passes
its compile-time code-unit length, excluding only the final terminator, so
`TEXT("A\0B")` has length three. Adjacent literals, raw literals and macros that
expand to a narrow literal are supported. Pass an unprefixed literal, not a
pointer, runtime expression or already-prefixed `u`/`L` literal. The result has
ordinary String ownership and allocation semantics; this is no static-storage
optimization. See [macro boundaries](Macros.md) for Windows SDK includes.

The pointer-and-length constructor requires a valid range, including when the length is zero. `Data()` is null-terminated, but embedded nulls require passing `Length()` to consumers. `View()` and `Data()` borrow storage and are valid only while a String sharing that storage remains alive. C# interop can copy UTF-16 units with an explicit length without transcoding; pinning, ownership and actual bindings are future work. There is no implicit conversion from UTF-8, platform strings, or culture-aware comparison. Platform APIs retain their current representations until their encoding boundaries are designed.


Search, split, trim, replace, insertion, removal, concatenation and joining operate on UTF-16 code units and return owning values. Default trimming uses the Unicode White_Space set; custom trim sets are literal code units. Split preserves empty entries by default, including for an empty input or a trailing separator; options can trim entries and remove empty results after trimming. Empty substring separators and empty replacement patterns throw `std::invalid_argument`. Insert, remove and ReplaceAt throw `std::out_of_range` for an index past the end and clamp removal length. Reverse-search start indices use `std::u16string_view::rfind` semantics. Implicit conversion to `std::u16string_view` borrows the same storage as `View()`; never retain it beyond its owner. Culture-sensitive comparison/casing and encoding conversion remain separate work; UTF-16 formatting is available as described below.

`String::Format` uses vendored {fmt} 11.2.0 to format UTF-16. Its format string is interpreted at runtime and invalid specifications throw `fmt::format_error`. String arguments are passed as length-aware views, preserving embedded nulls. User-defined types can provide `fmt::formatter<T, char16_t>`; formatting is separate from localized text translation.


## Reference API adaptation

The reference project's public String API has been reviewed against the UTF-16 owning contract. The following functionality is available without depending on platform localization or changing storage ownership:

| Area | API |
| --- | --- |
| Construction and storage | Empty, UTF-16 view, pointer/length, single code unit, repeated code unit, shared copy, source-emptying move, `Data`, `View`, `Length`, `IsEmpty`, `Clone`, `ToString`, `GetEmpty` |
| Operators and standard interoperability | Indexing, equality/order, concatenation, `operator+=`, `begin`, `end`, `size`, `length`, `c_str`, implicit UTF-16 view and explicit UTF-16 owning string/path/pointer/length/bool conversions |
| Searching | `Contains`, `IndexOf`, `LastIndexOf`, `IndexOfAny`, `StartsWith`, `EndsWith`, `Equals`, `CompareTo`, `IsValidIndex`; character/string and bounded-range overloads where applicable |
| Editing and character sets | Owning substring/trim, replace, replace-at, insert (including a single code unit), remove, quotes and transform; trim accepts views, character ranges or one or more `char16_t` arguments |
| Splitting and joining | Owning `Split`/`SplitAny`, borrowed `SplitView`/`SplitAnyView`, character-range separator sets, span/range/variadic `Concat` and `Join` |
| Borrowed slices | `SubstringView`, `TrimView`, `TrimStartView`, `TrimEndView`, `SplitView`, `SplitAnyView` |
| Formatting | `String::Format`, direct UTF-16 {fmt} formatting of String, and a scoped `ToString()` fallback in `String::Format` |

`size()` and `length()` count UTF-16 code units, excluding the terminator, consistently with `Length()` and iteration. The reference's terminator-inclusive `size()` is deliberately not copied. Explicit bool means nonempty; it does not validate Unicode. `operator+=` replaces the owning value with a newly concatenated immutable value and supports appending a view into its current storage. Explicit `std::filesystem::path` conversion uses the standard library's UTF-16 path conversion; unsupported/invalid encoding at that boundary can throw. No platform-default narrow encoding is inferred.

Forward bounded searches select `[startIndex, startIndex + count)`, clamping count to the remaining length without overflow. A start beyond the end returns `NotFound`/false, as existing unbounded searches do. Three-argument reverse searches select at most `count` code units ending at `startIndex` **inclusive**; the index is clamped to the last code unit. A match must fit entirely in that window. The existing two-argument reverse search retains `rfind` semantics, where the index limits the start of a candidate match. An empty reverse needle returns `min(startIndex, Length())`, including for an empty window/string.

Named View APIs return `std::u16string_view` (or a vector of views), never a String pretending to own borrowed bytes. They avoid substring storage allocations; split still allocates its result vector and arbitrary character-range adapters may allocate a temporary separator set. Results borrow original storage, not separator storage. Keep an owning String sharing that storage alive and do not replace its last owner while views are in use. Calling these named APIs on temporary/moved expressions is deleted to catch the most direct dangling-view mistake; an lvalue owner can still be destroyed or reassigned later. Empty and trimmed split entries follow the same rules as owning split. A character range passed to `Split`/`SplitView` is a separator set; a UTF-16 string/view is one whole separator, with `SplitAny`/`SplitAnyView` explicitly selecting a set instead.

Range joining accepts input ranges of String, UTF-16 string/view or pointers; it consumes them once. Variadic joining accepts one or more values convertible to UTF-16 views, and preserves embedded nulls in length-aware values. Raw null-terminated pointer inputs follow ordinary string-view termination rules. Empty ranges produce empty String values.

Direct {fmt} support is specialized only for `libe::String` with `char16_t`. Within `String::Format`, an argument without its own UTF-16 formatter can supply a `ToString()` result constructible as String; this conversion can throw and its exception propagates. No blanket formatter for every third-party type with a `ToString` member is installed.

The following reference APIs are deliberately **not** ported verbatim:

- `CurrentCulture`/`CurrentCultureIgnoreCase`, `ToLower`/`ToUpper`: the reference relies on process/platform character handling that is not a portable Unicode UTF-16 implementation. Do not apply narrow `std::tolower`/`std::toupper` to UTF-16 units or advertise ASCII-only results as general casing. A Unicode data/locale policy is required before adding these names.
- Narrow/wide constructors, `FromCodepage`, `AsCodepage`, narrow/wide string conversions and character-specific formatting conversions: these infer platform-dependent encodings or depend on `wchar_t` width. Add explicit encoding boundaries separately instead of weakening the UTF-16 contract.
- `FromLiteral`, `IsStringView`, `IsNullTerminate`, and `lock_thread_local`: the reference's literal helper also accepts borrowed arbitrary buffers inside String. String here always owns immutable, null-terminated storage, and `Data`/`View` already provide access without a thread-local copy. `TEXT` is only literal construction syntax. Static-literal storage optimization would require a distinct lifetime-safe design; no redundant copying factory is added under that name.
- `std::basic_format_string<wchar_t>` conversion and broad `std::formatter` extensions: formatting uses {fmt} with `char16_t`, with opt-in per-type formatters and the scoped fallback above.


Validation: the shared `NativeRuntimeTests` suite passes in Debug and Release on Windows/MSVC and WSL Linux, including the expanded String probe. Coverage includes bounded/empty searches, original-storage view identity, rejection of temporary-owner named views, splitting options, character ranges, generic/variadic joining, UTF-16 embedded nulls and unpaired surrogates, path/owning conversions, formatter width handling and throwing `ToString()` propagation. No source membership changed, so editing project regeneration was unnecessary.
