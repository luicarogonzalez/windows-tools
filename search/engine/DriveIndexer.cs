using System.ComponentModel;

namespace QuickSearch;

/// <summary>
/// Keeps a drive's index up to date, on its own thread: reads it in full at the start and then applies
/// the changes Windows reports. Without changes, the thread sleeps.
/// </summary>
internal sealed class DriveIndexer(char drive, Action<string> log, Action<bool> worked)
{
    /// <summary>Waits before applying a change, to collect the ones that come in a burst.</summary>
    private static readonly TimeSpan BatchDelay = TimeSpan.FromSeconds(1);
    private static readonly TimeSpan RetryDelay = TimeSpan.FromMinutes(1);

    private readonly AutoResetEvent _reloadRequested = new(false);
    private volatile VolumeIndex? _index;
    private volatile bool _loading = true;
    private volatile string _problem = "";

    public char Drive => drive;

    /// <summary>null while the drive is being read for the first time.</summary>
    public VolumeIndex? Index => _index;
    public bool Loading => _loading;
    public string Problem => _problem;

    public void Start() => new Thread(Run) { IsBackground = true, Name = $"Index {drive}:" }.Start();

    public void Reload()
    {
        _loading = true;
        _reloadRequested.Set();
    }

    private void Run()
    {
        while (true)
        {
            try
            {
                KeepUpdated();
            }
            catch (Exception e)
            {
                // The last index that could be built keeps answering.
                _problem = $"Could not update {drive}:";
                _loading = false;
                log($"{drive}: {(e is Win32Exception or IOException or InvalidDataException ? e.Message : e)}");
                _reloadRequested.WaitOne(RetryDelay);
            }
        }
    }

    private void KeepUpdated()
    {
        // Watching starts before reading: whatever changes during the read is applied at the end.
        using VolumeWatcher watcher = new(drive);
        bool reload = true;
        while (true)
        {
            if (reload)
            {
                _loading = true;
                _index = new VolumeIndex(drive);
                _loading = false;
                _problem = "";
                worked(true);
            }

            reload = WaitHandle.WaitAny([_reloadRequested, watcher.Arrived]) == 0;
            if (!reload)
                Thread.Sleep(BatchDelay);

            if (!watcher.TryTake(out HashSet<uint> changed))
                reload = true;
            if (!reload && changed.Count > 0)
            {
                _index!.Update(changed);
                worked(false);
            }
        }
    }
}
