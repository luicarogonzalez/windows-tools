namespace QuickSearch;

/// <summary>A segment's names, decompressed and directly accessible. Used and discarded.</summary>
internal sealed class SegmentNames
{
    private readonly byte[] _names;
    private readonly int[] _starts;

    public SegmentNames(int count, byte[] names)
    {
        _names = names;
        _starts = new int[count + 1];
        for (int i = 0; i < count; i++)
            _starts[i + 1] = _starts[i] + names.AsSpan(_starts[i]).IndexOf((byte)0) + 1;
    }

    public string Get(int index)
    {
        ReadOnlySpan<byte> bytes = _names.AsSpan(_starts[index], _starts[index + 1] - _starts[index] - 1);
        Span<char> name = stackalloc char[bytes.Length];
        return name[..NameCodec.Decode(bytes, name, ignoreAccents: false)].ToString();
    }
}

/// <summary>The record and folder of each name in a segment, decompressed. Used and discarded.</summary>
internal sealed class SegmentLinks
{
    public const int MaxBytesPerName = 3 + 5; // record difference + folder difference

    private const int DirectoryBit = 0x8000;
    private const int RecordMask = Segment.RecordCount - 1;

    // They may be longer than the number of names, if they come from a previous segment.
    private ushort[] _records = []; // record within the segment, plus DirectoryBit
    private uint[] _parents = [];
    private int _count;

    public SegmentLinks(int count, ReadOnlySpan<byte> links) => Load(count, links);

    /// <summary>Replaces the contents, reusing the memory if it is enough.</summary>
    public void Load(int count, ReadOnlySpan<byte> links)
    {
        _count = count;
        if (_records.Length < count)
        {
            _records = new ushort[count];
            _parents = new uint[count];
        }

        int record = 0;
        for (int i = 0; i < count; i++)
        {
            uint value = ReadNumber(ref links);
            record += (int)(value >> 1);
            _records[i] = PackRecord((uint)record, (value & 1) != 0);
        }

        uint parent = 0;
        for (int i = 0; i < count; i++)
        {
            uint value = ReadNumber(ref links);
            parent += (value >> 1) ^ (0 - (value & 1));
            _parents[i] = parent;
        }
    }

    public int GetRecord(int index) => _records[index] & RecordMask;

    public bool IsDirectory(int index) => (_records[index] & DirectoryBit) != 0;

    public uint GetParent(int index) => _parents[index];

    /// <summary>Position of a folder by its record, or -1 if it is not there or is not a folder.</summary>
    public int FindDirectory(uint record)
    {
        int target = (int)(record & RecordMask);
        int low = 0, high = _count - 1;
        while (low <= high)
        {
            int middle = (low + high) / 2;
            int current = GetRecord(middle);
            if (current == target)
                return IsDirectory(middle) ? middle : -1;
            if (current < target)
                low = middle + 1;
            else
                high = middle - 1;
        }
        return -1;
    }

    public static ushort PackRecord(uint record, bool isDirectory) =>
        (ushort)((record & RecordMask) | (isDirectory ? DirectoryBit : 0u));

    /// <summary>
    /// Records come sorted and the files in a folder tend to be together, so almost all of the
    /// differences fit in one byte and also repeat, which makes them very easy to compress.
    /// </summary>
    public static int Encode(List<ushort> records, List<uint> parents, Span<byte> destination)
    {
        int length = 0;
        int previousRecord = 0;
        foreach (ushort packed in records)
        {
            int record = packed & RecordMask;
            uint directory = (packed & DirectoryBit) != 0 ? 1u : 0u;
            WriteNumber((uint)(record - previousRecord) << 1 | directory, destination, ref length);
            previousRecord = record;
        }

        uint previousParent = 0;
        foreach (uint parent in parents)
        {
            int difference = (int)(parent - previousParent);
            WriteNumber((uint)(difference << 1) ^ (uint)(difference >> 31), destination, ref length);
            previousParent = parent;
        }
        return length;
    }

    /// <summary>7 bits per byte; the high bit means that the number continues.</summary>
    private static void WriteNumber(uint value, Span<byte> destination, ref int length)
    {
        for (; value >= 0x80; value >>= 7)
            destination[length++] = (byte)(value | 0x80);
        destination[length++] = (byte)value;
    }

    private static uint ReadNumber(ref ReadOnlySpan<byte> source)
    {
        uint value = 0;
        int read = 0;
        for (int shift = 0; ; shift += 7)
        {
            byte current = source[read++];
            value |= (uint)(current & 0x7F) << shift;
            if (current < 0x80)
                break;
        }
        source = source[read..];
        return value;
    }
}
