using System.ComponentModel;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace QuickSearch;

/// <summary>
/// Read-only access to an NTFS volume: locates the runs of the MFT on the disk and reads them
/// without going through the file system or the cache. Requires administrator rights.
/// </summary>
internal sealed unsafe partial class NtfsVolume
{
    private const uint AttributeListType = 0x20;
    private const uint FileNameType = 0x30;
    private const uint DataType = 0x80;
    private const uint FileSignature = 0x454C4946; // "FILE"
    private const ulong RecordNumberMask = 0x0000_FFFF_FFFF_FFFF;

    /// <summary>A contiguous run of the MFT: where it starts within the MFT and where it is on the disk.</summary>
    private readonly record struct Run(long MftOffset, long DiskOffset, long Length);

    private readonly List<Run> _runs = [];
    private readonly string _devicePath;
    private readonly int _clusterSize;

    public char Drive { get; }
    public int RecordSize { get; }
    public long MftLength { get; }
    public int RunCount => _runs.Count;

    public NtfsVolume(char drive)
    {
        Drive = char.ToUpperInvariant(drive);
        _devicePath = $@"\\.\{Drive}:";

        using SafeFileHandle handle = OpenHandle();

        VolumeData data;
        if (!DeviceIoControl(handle, FsctlGetNtfsVolumeData, null, 0, &data, (uint)sizeof(VolumeData), out _, null))
            throw new Win32Exception(Marshal.GetLastPInvokeError(), $"{Drive}: is not a readable NTFS volume");

        _clusterSize = (int)data.BytesPerCluster;
        RecordSize = (int)data.BytesPerFileRecordSegment;
        MftLength = data.MftValidDataLength;

        LocateMft(handle, data.MftStartLcn * _clusterSize);
    }

    /// <summary>Each thread opens its own: Windows serializes reads on the same synchronous handle.</summary>
    public SafeFileHandle OpenHandle()
    {
        SafeFileHandle handle = CreateFile(_devicePath, GenericRead, ShareAll, 0, OpenExisting, FlagNoBuffering, 0);
        if (handle.IsInvalid)
            throw new Win32Exception(Marshal.GetLastPInvokeError(), $"Could not open volume {Drive}:");
        return handle;
    }

    /// <summary>Reads a range of the MFT, which may be spread over several runs on the disk.</summary>
    public void ReadMft(SafeFileHandle handle, long offset, byte* destination, int length)
    {
        while (length > 0)
        {
            Run run = FindRun(offset);
            long skip = offset - run.MftOffset;
            int count = (int)Math.Min(length, run.Length - skip);

            ReadDisk(handle, run.DiskOffset + skip, destination, count);

            offset += count;
            destination += count;
            length -= count;
        }
    }

    /// <summary>
    /// Adds the names a file has right now, as NTFS sees them even if they have not been written to
    /// disk yet. If the file no longer exists, adds nothing.
    /// </summary>
    public void ReadCurrentNames(SafeFileHandle handle, uint record, List<StrayName> names)
    {
        byte* output = stackalloc byte[RecordHeaderSize + RecordSize];
        if (!TryReadCurrentRecord(handle, record, output) || *(ulong*)(output + RecordHeaderSize + 32) != 0)
            return;

        byte* data = output + RecordHeaderSize;
        List<long> extensions = FindExtensions(handle, data, FileNameType);
        AddNames(data);
        foreach (long extension in extensions)
        {
            if (extension != record && TryReadCurrentRecord(handle, extension, output) && (uint)*(ulong*)(data + 32) == record)
                AddNames(data);
        }

        void AddNames(byte* source)
        {
            FileNames found = new(source, RecordSize);
            while (found.Next())
                names.Add(new StrayName(record, found.IsDirectory, found.Parent, found.Name.ToString()));
        }
    }

    /// <summary>If the record is free, Windows returns the previous one in use; that is why the number is compared.</summary>
    private bool TryReadCurrentRecord(SafeFileHandle handle, long record, byte* output) =>
        DeviceIoControl(handle, FsctlGetNtfsFileRecord, &record, sizeof(long), output, (uint)(RecordHeaderSize + RecordSize), out _, null)
        && (*(ulong*)output & RecordNumberMask) == (ulong)record
        && *(uint*)(output + RecordHeaderSize) == FileSignature
        && (*(ushort*)(output + RecordHeaderSize + 22) & 1) != 0;

    /// <summary>
    /// NTFS replaces the last two bytes of each sector with a check number. This verifies it
    /// and restores the original bytes. Returns false if the record was only half written.
    /// </summary>
    public static bool ApplyFixup(byte* record, int recordSize)
    {
        int arrayOffset = *(ushort*)(record + 4);
        int sectors = *(ushort*)(record + 6) - 1;
        if (sectors < 1 || recordSize % sectors != 0 || arrayOffset + (sectors + 1) * 2 > recordSize)
            return false;

        int stride = recordSize / sectors;
        ushort* array = (ushort*)(record + arrayOffset);
        for (int i = 1; i <= sectors; i++)
        {
            ushort* tail = (ushort*)(record + i * stride - 2);
            if (*tail != array[0])
                return false;
            *tail = array[i];
        }
        return true;
    }

    /// <summary>
    /// Record 0 of the MFT describes the MFT itself. If it is heavily fragmented, the rest of the
    /// runs live in extension records that are located through the attribute list.
    /// </summary>
    private void LocateMft(SafeFileHandle handle, long firstRecordOffset)
    {
        byte* record = (byte*)NativeMemory.AlignedAlloc((nuint)RecordSize, 4096);
        try
        {
            ReadDisk(handle, firstRecordOffset, record, RecordSize);
            CheckRecord(record);
            AddDataRuns(record);

            foreach (long extension in FindExtensions(handle, record, DataType))
            {
                ReadMft(handle, extension * RecordSize, record, RecordSize);
                CheckRecord(record);
                AddDataRuns(record);
            }
        }
        finally
        {
            NativeMemory.AlignedFree(record);
        }

        _runs.Sort((a, b) => a.MftOffset.CompareTo(b.MftOffset));

        long expected = 0;
        foreach (Run run in _runs)
        {
            if (run.MftOffset != expected)
                throw new InvalidDataException($"{Drive}: a run of the MFT is missing at position {expected}");
            expected += run.Length;
        }
        if (expected < MftLength)
            throw new InvalidDataException($"{Drive}: the MFT is {MftLength} bytes long and only {expected} were located");
    }

    private void CheckRecord(byte* record)
    {
        if (*(uint*)record != FileSignature || !ApplyFixup(record, RecordSize))
            throw new InvalidDataException($"{Drive}: unreadable MFT record");
    }

    private void AddDataRuns(byte* record)
    {
        for (byte* attr = FirstAttribute(record); attr != null; attr = NextAttribute(record, attr))
        {
            bool unnamed = attr[9] == 0;
            bool nonResident = attr[8] != 0;
            if (*(uint*)attr == DataType && unnamed && nonResident)
                DecodeRuns(attr, _runs);
        }
    }

    /// <summary>Extension records that hold one type of attribute of this file.</summary>
    private List<long> FindExtensions(SafeFileHandle handle, byte* record, uint type)
    {
        List<long> extensions = [];
        for (byte* attr = FirstAttribute(record); attr != null; attr = NextAttribute(record, attr))
        {
            if (*(uint*)attr != AttributeListType)
                continue;

            if (attr[8] == 0)
            {
                CollectExtensions(attr + *(ushort*)(attr + 20), *(uint*)(attr + 16), type, extensions);
                continue;
            }

            long size = *(long*)(attr + 48);
            List<Run> listRuns = [];
            DecodeRuns(attr, listRuns);
            byte* list = (byte*)NativeMemory.AlignedAlloc((nuint)listRuns.Sum(r => r.Length), 4096);
            try
            {
                foreach (Run run in listRuns)
                    ReadDisk(handle, run.DiskOffset, list + run.MftOffset, checked((int)run.Length));
                CollectExtensions(list, size, type, extensions);
            }
            finally
            {
                NativeMemory.AlignedFree(list);
            }
        }
        return extensions;
    }

    private static void CollectExtensions(byte* list, long size, uint type, List<long> extensions)
    {
        for (long pos = 0; pos + 26 <= size;)
        {
            byte* entry = list + pos;
            int length = *(ushort*)(entry + 4);
            if (length < 26)
                break;

            long segment = (long)(*(ulong*)(entry + 16) & RecordNumberMask);
            bool unnamed = entry[6] == 0;
            if (*(uint*)entry == type && unnamed && segment != 0 && !extensions.Contains(segment))
                extensions.Add(segment);

            pos += length;
        }
    }

    /// <summary>Decodes the run list: lengths and relative offsets of variable size.</summary>
    private void DecodeRuns(byte* attr, List<Run> runs)
    {
        byte* p = attr + *(ushort*)(attr + 32);
        byte* end = attr + *(uint*)(attr + 4);
        long offset = *(long*)(attr + 16) * _clusterSize;
        long cluster = 0;

        while (p < end && *p != 0)
        {
            int lengthBytes = *p & 0xF;
            int offsetBytes = *p >> 4;
            p++;
            if (lengthBytes is 0 or > 8 || offsetBytes is 0 or > 8 || p + lengthBytes + offsetBytes > end)
                throw new InvalidDataException($"{Drive}: invalid run list");

            long length = ReadInteger(p, lengthBytes) * _clusterSize;
            p += lengthBytes;
            cluster += ReadInteger(p, offsetBytes);
            p += offsetBytes;

            runs.Add(new Run(offset, cluster * _clusterSize, length));
            offset += length;
        }
    }

    private static long ReadInteger(byte* p, int size)
    {
        long value = (sbyte)p[size - 1];
        for (int i = size - 2; i >= 0; i--)
            value = (value << 8) | p[i];
        return value;
    }

    private byte* FirstAttribute(byte* record) => ValidAttribute(record, record + *(ushort*)(record + 20));

    private byte* NextAttribute(byte* record, byte* attr) => ValidAttribute(record, attr + *(uint*)(attr + 4));

    private byte* ValidAttribute(byte* record, byte* attr)
    {
        byte* end = record + Math.Min(*(uint*)(record + 24), (uint)RecordSize);
        if (attr + 24 > end || *(uint*)attr == uint.MaxValue)
            return null;
        uint length = *(uint*)(attr + 4);
        return length >= 24 && attr + length <= end ? attr : null;
    }

    private Run FindRun(long offset)
    {
        foreach (Run run in _runs)
        {
            if (offset >= run.MftOffset && offset < run.MftOffset + run.Length)
                return run;
        }
        throw new InvalidDataException($"{Drive}: position {offset} is outside the MFT");
    }

    private void ReadDisk(SafeFileHandle handle, long offset, byte* destination, int length)
    {
        while (length > 0)
        {
            NativeOverlapped position = new() { OffsetLow = (int)offset, OffsetHigh = (int)(offset >> 32) };
            if (!ReadFile(handle, destination, (uint)length, out uint read, &position))
                throw new Win32Exception(Marshal.GetLastPInvokeError(), $"Error reading {Drive}: at position {offset}");
            if (read == 0)
                throw new EndOfStreamException($"{Drive}: unexpected end of the volume at position {offset}");

            offset += read;
            destination += read;
            length -= (int)read;
        }
    }

    private const uint GenericRead = 0x80000000;
    private const uint ShareAll = 7;
    private const uint OpenExisting = 3;
    private const uint FlagNoBuffering = 0x20000000;
    private const uint FsctlGetNtfsVolumeData = 0x00090064;
    private const uint FsctlGetNtfsFileRecord = 0x00090068;
    private const int RecordHeaderSize = 12; // number and length, before the record

    [StructLayout(LayoutKind.Sequential)]
    private struct VolumeData
    {
        public long VolumeSerialNumber, NumberSectors, TotalClusters, FreeClusters, TotalReserved;
        public uint BytesPerSector, BytesPerCluster, BytesPerFileRecordSegment, ClustersPerFileRecordSegment;
        public long MftValidDataLength, MftStartLcn, Mft2StartLcn, MftZoneStart, MftZoneEnd;
    }

    [LibraryImport("kernel32.dll", EntryPoint = "CreateFileW", SetLastError = true, StringMarshalling = StringMarshalling.Utf16)]
    private static partial SafeFileHandle CreateFile(
        string name, uint access, uint share, nint security, uint disposition, uint flags, nint template);

    [LibraryImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool ReadFile(
        SafeFileHandle handle, byte* buffer, uint count, out uint read, NativeOverlapped* overlapped);

    [LibraryImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool DeviceIoControl(
        SafeFileHandle handle, uint code, void* input, uint inputSize, void* output, uint outputSize,
        out uint returned, NativeOverlapped* overlapped);
}
