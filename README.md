# Re2Filtering

A thread-safe .NET library for matching input text against a set of regular expressions in linear time, powered by Google's [RE2](https://github.com/google/re2) (`FilteredRE2`) with Aho-Corasick prefiltering over extracted literal atoms.

```csharp
using Re2Filtering;

using var matcher = new Re2FilteredMatcher(minAtomLen: 3);
int fooId = matcher.Add(@"foo\d+");
int barId = matcher.Add("bar", caseSensitive: false);
matcher.Compile();

Span<int> ids = stackalloc int[16];
int count = matcher.MatchAll("foo42", ids);   // count = 1, ids[0] == fooId
```

## Features

- **Multi-pattern matching** — patterns are indexed by `FilteredRE2`, which extracts literal atoms, scans the input in a single pass with an Aho-Corasick automaton, and verifies only candidate expressions with RE2.
- **Linear-time guarantee** — RE2 uses finite automata rather than backtracking, avoiding catastrophic backtracking on pathological patterns.
- **Thread-safe after `Compile()`** — `MatchAll` and `MatchAllUtf8` may be called concurrently from multiple threads on a single compiled `Re2FilteredMatcher` instance.
- **UTF-8 native** — `MatchAll` encodes .NET strings to UTF-8 via `stackalloc` / `ArrayPool<byte>`, and `MatchAllUtf8` accepts `ReadOnlySpan<byte>` directly with no transcoding.
- **Target** — `net8.0`.
- **No external NuGet dependencies** — the managed library uses only the BCL and source-generated `[LibraryImport]` P/Invoke bindings.
- **Native libraries bundled** — `re2_filter` embeds `re2` and `abseil-cpp` statically into a single shared library per platform under `runtimes/<rid>/native/`.

## API

All public types live in the `Re2Filtering` namespace.

```csharp
using Re2Filtering;
```

| Member | Description |
|---|---|
| `Re2FilteredMatcher(int minAtomLen = 3)` | Creates a new matcher. `minAtomLen` sets the minimum length of literal atoms extracted from patterns. |
| `int Add(string pattern, bool caseSensitive = true)` | Adds an RE2 pattern before `Compile()` and returns its assigned identifier. Throws `ArgumentException` on invalid RE2 syntax. |
| `void Compile()` | Compiles all added patterns and builds the Aho-Corasick automaton over extracted atoms. Subsequent calls are ignored. |
| `int MatchAll(string text, Span<int> destinationIds)` | Writes matched pattern IDs into `destinationIds` and returns the total match count. If the return value exceeds `destinationIds.Length`, grow the buffer and retry. |
| `int MatchAllUtf8(ReadOnlySpan<byte> textUtf8, Span<int> destinationIds)` | Same as `MatchAll`, operating directly on UTF-8 bytes without UTF-16 transcoding. |
| `string GetPattern(int id)` | Returns the original pattern string for an identifier returned by `Add`. |
| `void Dispose()` | Releases the native `FilteredRE2` and Aho-Corasick resources via `SafeHandle`. |

Note that `FilteredRE2::AllMatches` reports matches in prefilter tree order rather than sorted ID order; sort `destinationIds[..count]` if deterministic ascending order is needed.

### Supported syntax

RE2 accepts most common regular expression constructs with linear-time execution, excluding features that require backtracking such as backreferences and lookaround assertions.

## Demo

`Re2Filtering.Demo` is a console application that compares `Re2FilteredMatcher` with a loop over .NET `Regex`:

```
dotnet run -c Release --project Re2Filtering.Demo
```

It covers a growing number of patterns (1 to 5000), one shared instance vs. separate instances across all threads, and catastrophic backtracking on `^(a+)+$`.

Sample results (16 logical processors, Release build), in lines per second:

| Patterns | `Regex` | `Regex` (Compiled) | `Re2FilteredMatcher` |
|---:|---:|---:|---:|
| 1 | 10,465,469 | 12,305,670 | 1,050,608 |
| 10 | 2,322,827 | 1,983,242 | 983,088 |
| 100 | 213,971 | 147,499 | 965,301 |
| 1000 | 19,131 | 8,090 | 934,635 |
| 5000 | 3,321 | — | 519,136 |

For a handful of patterns plain `Regex` is faster because P/Invoke and UTF-8 encoding dominate; as the pattern count grows into the hundreds or thousands, `Re2FilteredMatcher` pulls ahead substantially. Results depend on hardware, patterns, and input text.

## Native libraries

The package expects prebuilt binaries under `native/<rid>/` and maps them to `runtimes/<rid>/native/` on build, publish, and pack:

| RID | File |
|---|---|
| `win-x64` | `re2_filter.dll` |
| `linux-x64` | `re2_filter.so` |
| `linux-arm64` | `re2_filter.so` |
| `osx-arm64` | `re2_filter.dylib` |

At runtime, the custom `DllImportResolver` probes `runtimes/<rid>/native/` next to the application first (so `ProjectReference` builds work even without `deps.json` runtime entries), then falls back to default `NativeLibrary.TryLoad` resolution.

## Building the native library

Prerequisites: CMake 3.16+, Git, and a C++17 compiler. CMake fetches `abseil-cpp` and `re2` via `FetchContent` and links them statically into `re2_filter`:

```
cmake -S re2_filter -B re2_filter/build -DCMAKE_BUILD_TYPE=Release
cmake --build re2_filter/build --config Release
```

Copy the built library into the matching `native/<rid>/` directory before packing:

- Windows x64 (MSVC): `re2_filter/build/Release/re2_filter.dll` → `native/win-x64/`
- Linux x64: `re2_filter/build/re2_filter.so` → `native/linux-x64/`
- Linux ARM64: `re2_filter/build/re2_filter.so` → `native/linux-arm64/`
- macOS ARM64: `re2_filter/build/re2_filter.dylib` → `native/osx-arm64/`

## Building and packing the .NET library

```
dotnet build Re2Filtering -c Release
dotnet pack Re2Filtering -c Release
```

`dotnet pack` picks up binaries present under `native/<rid>/` and places them under `runtimes/<rid>/native/` inside the `.nupkg`.

## License

Add your chosen project license here. Both bundled native dependencies ([RE2](https://github.com/google/re2) and [Abseil](https://github.com/abseil/abseil-cpp)) are distributed under permissive open-source licenses (BSD-3-Clause and Apache-2.0, respectively).
