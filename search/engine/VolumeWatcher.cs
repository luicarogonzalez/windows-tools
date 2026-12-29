using System.ComponentModel;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace QuickSearch;

/// <summary>
/// Receives from Windows the notice of every file created, deleted, moved or renamed on a volume. It only
/// notes which MFT records changed: the current state of each one is read later.
/// </summary>
internal sealed unsafe partial class VolumeWatcher : IDisposable
{
    private const int BufferSize = 256 << 10;
    private const int MaxPending = 200_000; // with more changes than this it is better to read the whole disk again

    private readonly SafeFileHandle _root;
    private readonly Lock _lock = new();
    private HashSet<uint> _changed = [];
    private bool _lost;
    private Exception? _failure;

    /// <summary>Signaled when there are changes to apply.</summary>
    public AutoResetEvent Arrived { get; } = new(false);

    public VolumeWatcher(char drive)
    {
        _root = CreateFile($@"{drive}:\", ListDirectory, ShareAll, 0, OpenExisting, BackupSemantics, 0);
        if (_root.IsInvalid)
            throw new Win32Exception(Marshal.GetLastPInvokeError(), $"Cannot watch for changes on {drive}:");

        new Thread(Listen) { IsBackground = true, Name = $"Changes {drive}:" }.Start();
    }

    /// <summary>
    /// Returns the records that changed since last time. Returns false if there were so many changes that
    /// notices were lost and the disk has to be read again.
    /// </summary>
    public bool TryTake(out HashSet<uint> changed)
    {
        lock (_lock)
        {
            if (_failure is not null)
                throw new IOException(_failure.Message, _failure);

            changed = _changed;
            _changed = [];
            bool complete = !_lost;
            _lost = false;
            return complete;
        }
    }

    public void Dispose()
    {
        CancelIoEx(_root, null);
        _root.Dispose();
    }

    private void Listen()
    {
        byte* buffer = (byte*)NativeMemory.Alloc(BufferSize);
        try
        {
            while (true)
            {
                if (!ReadDirectoryChanges(_root, buffer, BufferSize, true, FileNames | FolderNames, out uint length, null, 0, ExtendedInformation))
                {
                    int error = Marshal.GetLastPInvokeError();
                    if (error != NotifyEnumDir)
                        throw new Win32Exception(error);
                    length = 0;
                }

                lock (_lock)
                {
                    if (length == 0 || _changed.Count > MaxPending)
                    {
                        _lost = true;
                        _changed.Clear();
                    }
                    else
                    {
                        Collect(buffer);
                    }
                }
                Arrived.Set();
            }
        }
        catch (Exception e) when (e is Win32Exception or ObjectDisposedException)
        {
            lock (_lock)
                _failure = e;
            Arrived.Set();
        }
        finally
        {
            NativeMemory.Free(buffer);
        }
    }

    private void Collect(byte* entry)
    {
        while (true)
        {
            // FILE_NOTIFY_EXTENDED_INFORMATION: FileId is at position 64. Its low 48 bits are the record.
            _changed.Add((uint)*(ulong*)(entry + 64));
            uint next = *(uint*)entry;
            if (next == 0)
                return;
            entry += next;
        }
    }

    private const uint ListDirectory = 1, ShareAll = 7, OpenExisting = 3, BackupSemantics = 0x02000000;
    private const uint FileNames = 1, FolderNames = 2;
    private const int ExtendedInformation = 2;
    private const int NotifyEnumDir = 1022;

    [LibraryImport("kernel32.dll", EntryPoint = "CreateFileW", SetLastError = true, StringMarshalling = StringMarshalling.Utf16)]
    private static partial SafeFileHandle CreateFile(
        string name, uint access, uint share, nint security, uint disposition, uint flags, nint template);

    [LibraryImport("kernel32.dll", EntryPoint = "ReadDirectoryChangesExW", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool ReadDirectoryChanges(
        SafeFileHandle directory, byte* buffer, uint size, [MarshalAs(UnmanagedType.Bool)] bool subtree, uint filter,
        out uint returned, NativeOverlapped* overlapped, nint completion, int informationClass);

    [LibraryImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool CancelIoEx(SafeFileHandle handle, NativeOverlapped* overlapped);
}
