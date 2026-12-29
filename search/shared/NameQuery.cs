using System.Buffers;
using System.IO.Enumeration;

namespace QuickSearch;

/// <summary>
/// A search, ready to run. With '*' or '?' the pattern must match the full name; otherwise the name
/// must contain every word, in any order and ignoring case.
/// </summary>
internal sealed class NameQuery
{
    /// <summary>The score that separates one category of result from the next. Lower is better.</summary>
    public const int RankStep = 256;

    private readonly string _phrase;
    private readonly string[] _otherTerms = [];

    public string? Pattern { get; }

    /// <summary>The longest word, which is the one that rules out the most names.</summary>
    public SearchValues<string>? MainTerm { get; }

    /// <summary>"cafe" finds "café", but if an accent is typed the text is searched as is.</summary>
    public bool IgnoreAccents { get; }

    public NameQuery(string query)
    {
        _phrase = query.Trim();
        IgnoreAccents = System.Text.Ascii.IsValid(_phrase);

        if (_phrase.AsSpan().IndexOfAny('*', '?') >= 0)
        {
            Pattern = _phrase;
            return;
        }

        string[] terms = _phrase.Split(' ', StringSplitOptions.RemoveEmptyEntries).OrderByDescending(t => t.Length).ToArray();
        if (terms.Length > 0)
        {
            MainTerm = SearchValues.Create([terms[0]], StringComparison.OrdinalIgnoreCase);
            _otherTerms = terms[1..];
        }
    }

    public bool IsEmpty => Pattern is null && MainTerm is null;

    /// <summary>A name's score, or -1 if it does not match.</summary>
    public int Score(ReadOnlySpan<char> name)
    {
        if (Pattern is not null)
            return FileSystemName.MatchesSimpleExpression(Pattern, name) ? Math.Min(name.Length, RankStep - 1) : -1;
        return name.IndexOfAny(MainTerm!) >= 0 ? ScoreCandidate(name) : -1;
    }

    /// <summary>The score of a name already known to contain the main word.</summary>
    public int ScoreCandidate(ReadOnlySpan<char> name)
    {
        foreach (string term in _otherTerms)
        {
            if (!name.Contains(term, StringComparison.OrdinalIgnoreCase))
                return -1;
        }

        int at = name.IndexOf(_phrase, StringComparison.OrdinalIgnoreCase);
        int rank;
        if (at < 0)
            rank = 4; // the words are there, but apart
        else if (at > 0)
            rank = char.IsLetterOrDigit(name[at - 1]) ? 3 : 2; // in the middle or at the start of a word
        else
            rank = name.Length == _phrase.Length || name[_phrase.Length] == '.' ? 0 : 1; // exact name, or its beginning

        return rank * RankStep + Math.Min(name.Length, RankStep - 1); // within a category, short names first
    }
}
