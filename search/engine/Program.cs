using System.ComponentModel;
using System.Diagnostics;
using System.Security.Principal;
using System.Text;
using QuickSearch;

const string Usage = """
    Usage:
      QuickSearchEngine [C: D: ...]          Searches interactively (without drives, uses every fixed NTFS drive)
      QuickSearchEngine measure C: <text>    Measures speed and memory
      QuickSearchEngine walk C: <text>       Measures the same search without an index, folder by folder
      QuickSearchEngine verify C:            Checks that the index has the same files Windows sees
      QuickSearchEngine service <SID>        Answers that user's search window (used by the Windows service)

    Needs administrator rights to read the MFT. It only reads: it changes nothing on the disk.
    """;

Console.OutputEncoding = new UTF8Encoding(false);

if (args is ["-h" or "--help" or "/?"])
{
    Console.WriteLine(Usage);
    return 0;
}

const string PauseFlag = "--pause"; // the elevated window closes by itself unless it is asked to wait
bool pause = args.Contains(PauseFlag);
args = args.Where(a => a != PauseFlag).ToArray();

using (WindowsIdentity identity = WindowsIdentity.GetCurrent())
{
    if (!new WindowsPrincipal(identity).IsInRole(WindowsBuiltInRole.Administrator))
        return RelaunchElevated(args);
}

int exitCode;
try
{
    exitCode = args switch
    {
        ["measure", var drive, .. var text] when text.Length > 0 && IsDrive(drive) => Checks.Measure(drive[0], string.Join(' ', text)),
        ["walk", var drive, .. var text] when text.Length > 0 && IsDrive(drive) => Checks.MeasureWalk(drive[0], string.Join(' ', text)),
        ["verify", var drive] when IsDrive(drive) => Checks.Verify(drive[0]),
        ["service", var userSid] => SearchService.Run(userSid),
        _ when args.All(IsDrive) => Interactive.Run(args.Length > 0 ? args.Select(a => a[0]) : VolumeIndex.FixedNtfsDrives()),
        _ => ShowUsage(),
    };
}
catch (Exception e) when (e is Win32Exception or IOException or InvalidDataException)
{
    Console.Error.WriteLine($"Error: {e.Message}");
    exitCode = 1;
}

if (pause)
{
    Console.Write("\nPress Enter to close.");
    Console.ReadLine();
}
return exitCode;

static bool IsDrive(string arg) => arg.Length is 2 or 3 && char.IsAsciiLetter(arg[0]) && arg[1..] is ":" or @":\";

static int ShowUsage()
{
    Console.Error.WriteLine(Usage);
    return 2;
}

static int RelaunchElevated(string[] args)
{
    ProcessStartInfo start = new(Environment.ProcessPath!) { UseShellExecute = true, Verb = "runas" };
    foreach (string arg in args)
        start.ArgumentList.Add(arg);
    start.ArgumentList.Add(PauseFlag);

    Console.WriteLine("Administrator rights are needed; another window will open.");
    try
    {
        using Process? process = Process.Start(start);
        process?.WaitForExit();
        return process?.ExitCode ?? 1;
    }
    catch (Win32Exception e) when (e.NativeErrorCode == 1223) // ERROR_CANCELLED
    {
        Console.Error.WriteLine("Permission denied.");
        return 1;
    }
}
