namespace QuickSearch;

/// <summary>A name within a volume's index.</summary>
internal readonly record struct Entry(int Segment, int Index);

/// <summary>A result and its score; lower is better.</summary>
internal readonly record struct Hit(int Score, Entry Entry, ResultKind Kind) : IComparable<Hit>
{
    // With equal scores the position decides, so that the order does not change from one search to the next.
    public int CompareTo(Hit other) =>
        (Score, Entry.Segment, Entry.Index).CompareTo((other.Score, other.Entry.Segment, other.Entry.Index));
}

/// <summary>
/// Counts every result and keeps only the best of each kind, so that searching for "a" does not fill the
/// memory and thousands of files of one kind do not bury the others.
/// </summary>
internal sealed class HitCollector(ResultKind? only)
{
    private static readonly IComparer<Hit> WorstFirst = Comparer<Hit>.Create((a, b) => b.CompareTo(a));

    private readonly PriorityQueue<Hit, Hit>[] _best =
        Enumerable.Range(0, ResultKinds.Count).Select(_ => new PriorityQueue<Hit, Hit>(WorstFirst)).ToArray();

    public int[] Counts { get; } = new int[ResultKinds.Count];

    public IEnumerable<Hit> Best => _best.SelectMany(kind => kind.UnorderedItems).Select(item => item.Element);

    /// <summary>How many results of a kind are returned: more if only that one was asked for.</summary>
    public static int Capacity(ResultKind kind, ResultKind? only) => only is not null ? 100 : kind == ResultKind.Other ? 40 : 10;

    public void Add(int score, Entry entry, ResultKind kind)
    {
        if (only is not null && kind != only)
            return;

        Counts[(int)kind]++;
        Hit hit = new(score, entry, kind);
        PriorityQueue<Hit, Hit> best = _best[(int)kind];
        if (best.Count < Capacity(kind, only))
            best.Enqueue(hit, hit);
        else if (hit.CompareTo(best.Peek()) < 0)
            best.DequeueEnqueue(hit, hit);
    }
}
