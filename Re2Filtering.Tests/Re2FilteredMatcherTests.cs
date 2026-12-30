using System.Text;
using Re2Filtering;
using Xunit;

namespace Re2Filtering.Tests;

public class Re2FilteredMatcherTests
{
    private static Re2FilteredMatcher CreateCompiled(
        IEnumerable<string> patterns,
        bool caseSensitive = true,
        int minAtomLen = 3)
    {
        var matcher = new Re2FilteredMatcher(minAtomLen);
        try
        {
            foreach (string pattern in patterns)
                matcher.Add(pattern, caseSensitive);

            matcher.Compile();
            return matcher;
        }
        catch
        {
            matcher.Dispose();
            throw;
        }
    }

    private static int[] MatchSorted(Re2FilteredMatcher matcher, string text)
    {
        int[] buffer = new int[16];
        int total = matcher.MatchAll(text, buffer);
        if (total > buffer.Length)
        {
            buffer = new int[total];
            total = matcher.MatchAll(text, buffer);
        }

        int[] result = buffer.AsSpan(0, total).ToArray();
        Array.Sort(result);
        return result;
    }

    [Fact]
    public void ReturnsAllMatchingPatternsAndOriginalStrings()
    {
        using var matcher = CreateCompiled([@"world\d+", "nothing", @"error: \w+ timeout"]);
        Assert.Equal([0, 2], MatchSorted(matcher, "error: db timeout, world42"));
        Assert.Equal(@"world\d+", matcher.GetPattern(0));
        Assert.Equal("nothing", matcher.GetPattern(1));
        Assert.Equal(@"error: \w+ timeout", matcher.GetPattern(2));
    }

    [Fact]
    public void ReportsEachPatternOnce()
    {
        using var matcher = CreateCompiled(["ab"], minAtomLen: 2);
        Assert.Equal([0], MatchSorted(matcher, "ababab"));
    }

    [Theory]
    [InlineData("^$", 1)]
    [InlineData("x", 0)]
    public void HandlesEmptyText(string pattern, int expectedMatches)
    {
        using var matcher = CreateCompiled([pattern]);
        Assert.Equal(expectedMatches, MatchSorted(matcher, "").Length);
    }

    [Fact]
    public void SupportsUnicodeAndUtf8Span()
    {
        using var matcher = CreateCompiled(["привет", "^.$"]);
        Assert.Equal([0], MatchSorted(matcher, "ну привет"));
        Assert.Equal([1], MatchSorted(matcher, "ж"));

        Span<int> ids = stackalloc int[8];
        int count = matcher.MatchAllUtf8(Encoding.UTF8.GetBytes("ну привет"), ids);
        Assert.Equal(1, count);
        Assert.Equal(0, ids[0]);
    }

    // FilteredRE2 returns lowercased atoms, so the prefilter must lowercase non-ASCII text too.
    [Theory]
    [InlineData("Привет", "Привет", true)]
    [InlineData("привет", "ПРИВЕТ", false)]
    [InlineData("Ärger", "Ärger", true)]
    public void MatchesNonAsciiUpperCase(string pattern, string text, bool caseSensitive)
    {
        using var matcher = CreateCompiled([pattern], caseSensitive);
        Assert.Equal([0], MatchSorted(matcher, text));
    }

    [Fact]
    public void RespectsCaseSensitivityPerPattern()
    {
        using var matcher = new Re2FilteredMatcher();
        int strictId = matcher.Add("abc", caseSensitive: true);
        int relaxedId = matcher.Add("abc", caseSensitive: false);
        matcher.Compile();

        Assert.Equal([relaxedId], MatchSorted(matcher, "ABC"));
        Assert.Equal([strictId, relaxedId], MatchSorted(matcher, "abc"));
    }

    [Fact]
    public void ReportsTotalCountWhenDestinationBufferIsTooSmall()
    {
        using var matcher = CreateCompiled(["alpha", "alpha1", "alpha12"]);
        Span<int> tiny = stackalloc int[1];

        int total = matcher.MatchAll("alpha12", tiny);
        Assert.Equal(3, total);

        Span<int> full = stackalloc int[total];
        Assert.Equal(3, matcher.MatchAll("alpha12", full));
        full.Sort();
        Assert.Equal([0, 1, 2], full.ToArray());
    }

    [Fact]
    public void ThrowsOnInvalidPattern()
    {
        using var matcher = new Re2FilteredMatcher();
        Assert.Equal(0, matcher.Add("ok"));
        Assert.Throws<ArgumentException>(() => matcher.Add("("));
    }

    [Fact]
    public void EnforcesLifecycleAndRejectsNullArguments()
    {
        using var matcher = new Re2FilteredMatcher();
        Assert.Throws<ArgumentNullException>(() => matcher.Add(null!));
        Assert.Throws<InvalidOperationException>(() => matcher.MatchAll("a", stackalloc int[4]));

        matcher.Add("abc");
        matcher.Compile();
        matcher.Compile(); // idempotent

        Assert.Throws<InvalidOperationException>(() => matcher.Add("def"));
        Assert.Throws<ArgumentNullException>(() => matcher.MatchAll(null!, stackalloc int[4]));
    }

    [Fact]
    public void ThrowsAfterDispose()
    {
        var matcher = CreateCompiled(["abc"]);
        matcher.Dispose();
        matcher.Dispose();

        Assert.Throws<ObjectDisposedException>(() => matcher.Add("def"));
        Assert.Throws<ObjectDisposedException>(() => matcher.Compile());
        Assert.Throws<ObjectDisposedException>(() => matcher.MatchAll("abc", new int[4]));
        Assert.Throws<ObjectDisposedException>(() => matcher.MatchAllUtf8("abc"u8, new int[4]));
    }

    [Fact]
    public void IsThreadSafeAfterCompile()
    {
        using var matcher = CreateCompiled(Enumerable.Range(0, 100).Select(i => $"id={i};"));
        Parallel.For(0, 20_000, new ParallelOptions { MaxDegreeOfParallelism = 16 }, i =>
            Assert.Equal([i % 100], MatchSorted(matcher, $"id={i % 100};")));
    }
}