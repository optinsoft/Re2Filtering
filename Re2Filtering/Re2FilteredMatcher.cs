using System.Reflection;
using System.Buffers;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace Re2Filtering;

/// <summary>
/// Matches input text against a collection of RE2 regular expressions
/// using Aho-Corasick prefiltering over extracted literal atoms.
/// </summary>
public sealed partial class Re2FilteredMatcher : IDisposable
{
    private sealed class FilterHandle() : SafeHandleZeroOrMinusOneIsInvalid(ownsHandle: true)
    {
        protected override bool ReleaseHandle()
        {
            NativeMethods.Destroy(handle);
            return true;
        }
    }

    private readonly FilterHandle _handle;
    private readonly List<string> _patternsById = [];
    private bool _compiled;

    /// <summary>
    /// Initializes a new instance of the <see cref="Re2FilteredMatcher"/> class.
    /// </summary>
    /// <param name="minAtomLen">Minimum length of literal atoms extracted from patterns.</param>
    /// <exception cref="OutOfMemoryException">Failed to allocate the native filter instance.</exception>
    public Re2FilteredMatcher(int minAtomLen = 3)
    {
        nint raw = NativeMethods.Create(minAtomLen);
        if (raw == 0)
            throw new OutOfMemoryException("Failed to create FilteredRE2.");

        _handle = new FilterHandle();
        Marshal.InitHandle(_handle, raw);
    }

    /// <summary>
    /// Adds a regular expression to the matcher before <see cref="Compile"/> is called.
    /// </summary>
    /// <param name="pattern">Regular expression pattern in RE2 syntax.</param>
    /// <param name="caseSensitive"><see langword="true"/> to perform case-sensitive matching; otherwise, <see langword="false"/>.</param>
    /// <returns>The numeric identifier assigned to the added pattern.</returns>
    /// <exception cref="ObjectDisposedException">The matcher has been disposed.</exception>
    /// <exception cref="InvalidOperationException">Called after <see cref="Compile"/>.</exception>
    /// <exception cref="ArgumentException">The pattern is not a valid RE2 expression.</exception>
    public int Add(string pattern, bool caseSensitive = true)
    {
        ObjectDisposedException.ThrowIf(_handle.IsClosed, this);
        if (_compiled)
            throw new InvalidOperationException("Cannot add patterns after Compile().");

        int byteCount = Encoding.UTF8.GetByteCount(pattern);
        byte[]? rented = byteCount > 512 ? ArrayPool<byte>.Shared.Rent(byteCount) : null;
        Span<byte> utf8 = rented is not null ? rented.AsSpan(0, byteCount) : stackalloc byte[byteCount];

        try
        {
            Encoding.UTF8.GetBytes(pattern, utf8);
            int err = NativeMethods.Add(_handle.DangerousGetHandle(), utf8, (nuint)utf8.Length, caseSensitive ? 1 : 0, out int id);
            GC.KeepAlive(_handle);
            if (err != 0)
                throw new ArgumentException($"RE2 compilation error (code {err}) for pattern: {pattern}");

            while (_patternsById.Count <= id)
                _patternsById.Add(string.Empty);

            _patternsById[id] = pattern;
            return id;
        }
        finally
        {
            if (rented is not null)
                ArrayPool<byte>.Shared.Return(rented);
        }
    }

    /// <summary>
    /// Compiles all added patterns and builds the Aho-Corasick automaton over extracted atoms.
    /// Subsequent calls are ignored.
    /// </summary>
    /// <exception cref="ObjectDisposedException">The matcher has been disposed.</exception>
    /// <exception cref="InvalidOperationException">Native compilation failed.</exception>
    public void Compile()
    {
        ObjectDisposedException.ThrowIf(_handle.IsClosed, this);
        if (_compiled) return;

        int rc = NativeMethods.Compile(_handle.DangerousGetHandle());
        GC.KeepAlive(_handle);
        if (rc != 0)
            throw new InvalidOperationException($"Compile() failed with code: {rc}");

        _compiled = true;
    }

    /// <summary>
    /// Finds all patterns matching <paramref name="text"/> and writes their identifiers into <paramref name="destinationIds"/>.
    /// </summary>
    /// <param name="text">The input text to search.</param>
    /// <param name="destinationIds">The buffer that receives matched pattern identifiers.</param>
    /// <returns>
    /// The total number of matches. If this exceeds the length of <paramref name="destinationIds"/>,
    /// resize the buffer and call the method again.
    /// </returns>
    /// <exception cref="ObjectDisposedException">The matcher has been disposed.</exception>
    /// <exception cref="InvalidOperationException">Called before <see cref="Compile"/> or a native error occurred.</exception>
    public int MatchAll(string text, Span<int> destinationIds)
    {
        int byteCount = Encoding.UTF8.GetByteCount(text);
        byte[]? rented = byteCount > 1024 ? ArrayPool<byte>.Shared.Rent(byteCount) : null;
        Span<byte> utf8 = rented is not null ? rented.AsSpan(0, byteCount) : stackalloc byte[byteCount];

        try
        {
            Encoding.UTF8.GetBytes(text, utf8);
            return MatchAllUtf8(utf8, destinationIds);
        }
        finally
        {
            if (rented is not null)
                ArrayPool<byte>.Shared.Return(rented);
        }
    }

    /// <summary>
    /// Finds all patterns matching UTF-8 encoded text without transcoding from UTF-16.
    /// </summary>
    /// <param name="textUtf8">The UTF-8 encoded input text to search.</param>
    /// <param name="destinationIds">The buffer that receives matched pattern identifiers.</param>
    /// <returns>
    /// The total number of matches. If this exceeds the length of <paramref name="destinationIds"/>,
    /// resize the buffer and call the method again.
    /// </returns>
    /// <exception cref="ObjectDisposedException">The matcher has been disposed.</exception>
    /// <exception cref="InvalidOperationException">Called before <see cref="Compile"/> or a native error occurred.</exception>
    public int MatchAllUtf8(ReadOnlySpan<byte> textUtf8, Span<int> destinationIds)
    {
        ObjectDisposedException.ThrowIf(_handle.IsClosed, this);
        if (!_compiled)
            throw new InvalidOperationException("Call Compile() first.");

        // FilteredRE2 atoms are lowercase. The native code folds ASCII itself,
        // so a lowercased copy is needed only for non-ASCII text.
        byte[]? rented = null;
        ReadOnlySpan<byte> lower = textUtf8;
        if (!Ascii.IsValid(textUtf8))
        {
            // Lowercasing can make UTF-8 longer; 3x also covers invalid bytes (U+FFFD).
            rented = ArrayPool<byte>.Shared.Rent(checked(textUtf8.Length * 3));
            lower = rented.AsSpan(0, ToLowerUtf8(textUtf8, rented));
        }

        try
        {
            int total = NativeMethods.MatchAll(_handle.DangerousGetHandle(), textUtf8, (nuint)textUtf8.Length,
                lower, (nuint)lower.Length, destinationIds, destinationIds.Length);
            GC.KeepAlive(_handle);
            if (total < 0)
                throw new InvalidOperationException("re2_filter_match_all failed.");

            return total;
        }
        finally
        {
            if (rented is not null)
                ArrayPool<byte>.Shared.Return(rented);
        }
    }

    private static int ToLowerUtf8(ReadOnlySpan<byte> source, Span<byte> destination)
    {
        int written = 0;
        while (!source.IsEmpty)
        {
            Rune.DecodeFromUtf8(source, out Rune rune, out int consumed);
            written += Rune.ToLowerInvariant(rune).EncodeToUtf8(destination[written..]);
            source = source[consumed..];
        }
        return written;
    }

    /// <summary>
    /// Returns the original pattern string associated with the identifier returned by <see cref="Add"/>.
    /// </summary>
    /// <param name="id">The pattern identifier.</param>
    /// <returns>The original regular expression pattern string.</returns>
    public string GetPattern(int id) => _patternsById[id];

    /// <summary>
    /// Releases the native resources held by this matcher.
    /// </summary>
    public void Dispose() => _handle.Dispose();

    private static partial class NativeMethods
    {
        private const string LibName = "re2_filter";

        static NativeMethods() =>
            NativeLibrary.SetDllImportResolver(typeof(NativeMethods).Assembly, Resolve);

        private static nint Resolve(string name, Assembly assembly, DllImportSearchPath? path)
        {
            if (name != LibName)
                return 0;

            string fileName =
                OperatingSystem.IsWindows() ? "re2_filter.dll" :
                OperatingSystem.IsMacOS() ? "re2_filter.dylib" :
                "re2_filter.so";

            // Files copied by a project reference are not listed in deps.json, so probe them explicitly.
            string os =
                OperatingSystem.IsWindows() ? "win" :
                OperatingSystem.IsMacOS() ? "osx" :
                "linux";
            string rid = $"{os}-{RuntimeInformation.ProcessArchitecture.ToString().ToLowerInvariant()}";
            string local = Path.Combine(AppContext.BaseDirectory, "runtimes", rid, "native", fileName);

            if (File.Exists(local))
                return NativeLibrary.Load(local);

            if (NativeLibrary.TryLoad(fileName, assembly, path, out nint handle))
                return handle;

            throw new DllNotFoundException($"Native library '{fileName}' not found (probed '{local}').");
        }

        [LibraryImport(LibName, EntryPoint = "re2_filter_create")]
        internal static partial nint Create(int minAtomLen);

        [LibraryImport(LibName, EntryPoint = "re2_filter_destroy")]
        internal static partial void Destroy(nint handle);

        [LibraryImport(LibName, EntryPoint = "re2_filter_add")]
        internal static partial int Add(
            nint handle,
            ReadOnlySpan<byte> patternUtf8,
            nuint patternLen,
            int caseSensitive,
            out int outId);

        [LibraryImport(LibName, EntryPoint = "re2_filter_compile")]
        internal static partial int Compile(nint handle);

        [LibraryImport(LibName, EntryPoint = "re2_filter_match_all")]
        internal static partial int MatchAll(
            nint handle,
            ReadOnlySpan<byte> textUtf8,
            nuint textLen,
            ReadOnlySpan<byte> lowerUtf8,
            nuint lowerLen,
            Span<int> outIds,
            int outCapacity);
    }
}