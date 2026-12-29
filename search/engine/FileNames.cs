namespace QuickSearch;

/// <summary>Goes through the names stored in an MFT record. A file has one for each hard link.</summary>
internal unsafe ref struct FileNames
{
    private const uint FileNameAttribute = 0x30;
    private const uint DirectoryInName = 0x10000000;

    private readonly byte* _end;
    private byte* _attribute;

    public uint Parent { get; private set; }
    public bool IsDirectory { get; private set; }
    public ReadOnlySpan<char> Name { get; private set; }

    public FileNames(byte* record, int recordSize)
    {
        _end = record + Math.Min(*(uint*)(record + 24), (uint)recordSize);
        _attribute = record + *(ushort*)(record + 20);
    }

    public bool Next()
    {
        while (_attribute + 24 <= _end)
        {
            byte* attribute = _attribute;
            uint type = *(uint*)attribute;
            uint length = *(uint*)(attribute + 4);
            if (type > FileNameAttribute || length < 24 || attribute + length > _end)
                return false; // attributes are sorted by type
            _attribute += length;

            byte* value = attribute + *(ushort*)(attribute + 20);
            if (type != FileNameAttribute || attribute[8] != 0 || value + 66 > attribute + length)
                continue;

            int nameLength = value[64];
            bool dosOnly = value[65] == 2; // short alias such as LONGFI~1.TXT
            if (dosOnly || value + 66 + nameLength * 2 > attribute + length)
                continue;

            Parent = (uint)*(ulong*)value;
            IsDirectory = (*(uint*)(value + 56) & DirectoryInName) != 0;
            Name = new ReadOnlySpan<char>(value + 66, nameLength);
            return true;
        }
        return false;
    }
}
