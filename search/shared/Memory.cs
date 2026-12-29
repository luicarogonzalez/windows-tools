using System.Diagnostics;
using System.Runtime.InteropServices;

namespace QuickSearch;

internal static partial class Memory
{
    /// <summary>Gives temporary memory that is no longer used back to Windows.</summary>
    public static void Trim() => GC.Collect(GC.MaxGeneration, GCCollectionMode.Aggressive, blocking: true, compacting: true);

    /// <summary>
    /// Besides releasing what is temporary, lets Windows use the program's RAM for something else while it is
    /// idle. Whatever is needed comes back by itself when it is used.
    /// </summary>
    public static void Rest()
    {
        Trim();
        using Process process = Process.GetCurrentProcess();
        EmptyWorkingSet(process.Handle);
    }

    /// <summary>Private memory of the whole process, including .NET, after releasing what is temporary.</summary>
    public static long TrimAndMeasure()
    {
        Trim();
        using Process process = Process.GetCurrentProcess();
        return process.PrivateMemorySize64;
    }

    [LibraryImport("kernel32.dll", EntryPoint = "K32EmptyWorkingSet")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool EmptyWorkingSet(nint process);
}
