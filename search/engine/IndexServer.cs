using System.IO.Pipes;
using System.Security.AccessControl;
using System.Security.Principal;

namespace QuickSearch;

/// <summary>
/// Keeps the index of every drive and answers the window's searches over a local pipe.
/// It runs with administrator rights, so it only accepts the user who installed it and never over the network.
/// </summary>
internal sealed class IndexServer(SecurityIdentifier user, Action<string> log) : IDisposable
{
    private const int MaxClients = 8;
    private static readonly TimeSpan RequestTimeout = TimeSpan.FromSeconds(10);
    private static readonly TimeSpan IdleDelay = TimeSpan.FromSeconds(5);
    private static readonly TimeSpan BusyInterval = TimeSpan.FromSeconds(30);

    private readonly CancellationTokenSource _stop = new();
    private readonly List<DriveIndexer> _drives = [];
    private Timer? _rest;
    private Timer? _busyRest;
    private int _busyRestScheduled;

    public void Start()
    {
        _rest = new Timer(_ => Memory.Rest());
        _busyRest = new Timer(_ =>
        {
            Volatile.Write(ref _busyRestScheduled, 0);
            Memory.Rest();
        });

        foreach (char drive in VolumeIndex.FixedNtfsDrives())
            _drives.Add(new DriveIndexer(drive, log, OnWorked));
        foreach (DriveIndexer drive in _drives)
            drive.Start();
        _ = ListenAsync();
    }

    public void Dispose()
    {
        _stop.Cancel();
        _rest?.Dispose();
        _busyRest?.Dispose();
    }

    private void OnWorked(bool wasFullRead)
    {
        if (wasFullRead)
            Schedule(_rest, IdleDelay);
        else if (Interlocked.Exchange(ref _busyRestScheduled, 1) == 0)
            Schedule(_busyRest, BusyInterval); // with constant changes, cleans up every so often and not after each one
    }

    private async Task ListenAsync()
    {
        while (!_stop.IsCancellationRequested)
        {
            NamedPipeServerStream? pipe = null;
            try
            {
                pipe = NamedPipeServerStreamAcl.Create(
                    Protocol.PipeName, PipeDirection.InOut, MaxClients, PipeTransmissionMode.Byte,
                    PipeOptions.Asynchronous, inBufferSize: 0, outBufferSize: 0, CreateSecurity());
                await pipe.WaitForConnectionAsync(_stop.Token);
                _ = AnswerAsync(pipe);
            }
            catch (OperationCanceledException)
            {
                pipe?.Dispose();
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException)
            {
                // Too many clients at once, or one that left right as it connected.
                pipe?.Dispose();
                await Task.Delay(100);
            }
        }
    }

    private PipeSecurity CreateSecurity()
    {
        PipeSecurity security = new();
        security.AddAccessRule(new PipeAccessRule(new SecurityIdentifier(WellKnownSidType.NetworkSid, null), PipeAccessRights.FullControl, AccessControlType.Deny));
        security.AddAccessRule(new PipeAccessRule(WindowsIdentity.GetCurrent().User!, PipeAccessRights.FullControl, AccessControlType.Allow));
        security.AddAccessRule(new PipeAccessRule(user, PipeAccessRights.ReadWrite, AccessControlType.Allow));
        return security;
    }

    private async Task AnswerAsync(NamedPipeServerStream pipe)
    {
        using CancellationTokenSource timeout = CancellationTokenSource.CreateLinkedTokenSource(_stop.Token);
        timeout.CancelAfter(RequestTimeout);
        try
        {
            await using (pipe)
            {
                SearchRequest request = await Protocol.ReadRequestAsync(pipe, timeout.Token);
                await Protocol.WriteAsync(pipe, Answer(request), timeout.Token);
                _ = await pipe.ReadAsync(new byte[1], timeout.Token); // waits for the client to finish reading and close
            }
        }
        catch (Exception e) when (e is IOException or OperationCanceledException or InvalidDataException)
        {
            // The window cancelled or sent something invalid: it does not affect the other searches.
        }
        catch (Exception e)
        {
            log($"Error while answering a search: {e}");
        }
        Schedule(_rest, IdleDelay);
    }

    private SearchResponse Answer(SearchRequest request)
    {
        if (request.Reload)
            _drives.ForEach(d => d.Reload());

        int[] counts = new int[ResultKinds.Count];
        List<RankedPath> best = [];
        NameQuery query = new(request.Query);
        if (!query.IsEmpty)
        {
            bool everywhere = request.Drive == '\0';
            foreach (VolumeIndex index in _drives.Where(d => everywhere || d.Drive == request.Drive).Select(d => d.Index).OfType<VolumeIndex>())
            {
                SearchResult result = index.Search(query, everywhere ? null : request.Folder, request.Kind);
                best.AddRange(result.Best);
                for (int i = 0; i < counts.Length; i++)
                    counts[i] += result.Counts[i];
            }
        }

        // Each drive sends the best of each kind; here they are chosen again among all of them.
        List<FoundItem> items = best
            .GroupBy(b => b.Kind)
            .SelectMany(g => g.OrderBy(b => b.Score).ThenBy(b => b.Path.Length).Take(HitCollector.Capacity(g.Key, request.Kind)))
            .OrderBy(b => b.Score).ThenBy(b => b.Path.Length)
            .Select(b => new FoundItem(b.Path, b.Score, b.Kind)).ToList();
        string problem = string.Join(" · ", _drives.Select(d => d.Problem).Where(p => p.Length > 0));
        return new SearchResponse(counts, _drives.Any(d => d.Loading), problem, items);
    }

    private static void Schedule(Timer? timer, TimeSpan delay)
    {
        try
        {
            timer?.Change(delay, Timeout.InfiniteTimeSpan);
        }
        catch (ObjectDisposedException)
        {
            // The service is shutting down.
        }
    }
}
