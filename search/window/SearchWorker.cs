using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Security.Principal;

namespace QuickSearch;

/// <param name="Kind">The chosen tab; null for all kinds.</param>
internal sealed record SearchJob(string Text, FolderScope? Folder, ResultKind? Kind, bool Reload);

/// <param name="Rows">Sorted from best to worst.</param>
/// <param name="Counts">Total number of results of each kind.</param>
/// <param name="IsRecent">There is no text: these are the recently opened files.</param>
/// <param name="IsRepeat">It is the same search as before, with more complete data.</param>
internal sealed record SearchOutcome(SearchJob Job, List<ResultRow> Rows, int[] Counts, bool Loading, string Problem, bool IsRecent, bool IsRepeat);

/// <summary>
/// Runs the searches on a separate thread so that typing never stalls. If several arrive in a row, only
/// the last one is handled.
/// </summary>
internal sealed class SearchWorker
{
    private static readonly TimeSpan TypingPause = TimeSpan.FromMilliseconds(30);
    private static readonly TimeSpan RepeatWhileLoading = TimeSpan.FromSeconds(1);
    private const int MaxAppsInAll = 5;
    private static readonly TimeSpan CatalogAge = TimeSpan.FromMinutes(5);

    private readonly AutoResetEvent _arrived = new(false);
    private readonly ShellIcons _icons = new();
    private readonly AppCatalog _apps = new();
    private readonly JumpLists _jumpLists;
    private SearchJob? _pending;
    private string? _pendingApp;
    private DateTime _appsLoadedAt;
    private volatile bool _active;

    /// <summary>Called from the search thread.</summary>
    public event Action<SearchOutcome>? Found;

    /// <summary>What an application offers to open has been read. Called from the search thread.</summary>
    public event Action<string, List<JumpGroup>>? JumpListRead;

    public SearchWorker() => _jumpLists = new JumpLists(_icons);

    /// <summary>While the window is hidden, searches are not repeated.</summary>
    public bool Active { set => _active = value; }

    public void Start()
    {
        Thread thread = new(Run) { IsBackground = true, Name = "Search" };
        thread.SetApartmentState(ApartmentState.STA); // required by the icons and the application list
        thread.Start();
    }

    public void Post(SearchJob job)
    {
        Volatile.Write(ref _pending, job);
        _arrived.Set();
    }

    /// <summary>Asks for what an application offers to open. If several are asked for in a row, only the last one is handled.</summary>
    public void PostApp(string launchName)
    {
        Volatile.Write(ref _pendingApp, launchName);
        _arrived.Set();
    }

    private void Run()
    {
        RefreshApps(); // before the first search, so that it does not have to wait for it
        SearchJob? last = null;
        bool loading = false;
        while (true)
        {
            bool arrived = _arrived.WaitOne(loading && _active ? RepeatWhileLoading : Timeout.InfiniteTimeSpan);
            if (arrived)
                Thread.Sleep(TypingPause);

            SearchJob? posted = Interlocked.Exchange(ref _pending, null);
            if (posted is null && Interlocked.Exchange(ref _pendingApp, null) is { } app)
            {
                JumpListRead?.Invoke(app, _jumpLists.Read(app));
                continue;
            }
            if (arrived && posted is null)
                continue; // the notice was for something already handled
            if ((posted ?? last) is not { } job)
                continue;

            loading = Search(job, repeat: posted is null);
            last = job with { Reload = false };
            if (Volatile.Read(ref _pending) is null)
                RefreshApps();
            if (Volatile.Read(ref _pendingApp) is not null)
                _arrived.Set(); // arrived during the search
        }
    }

    /// <summary>Returns whether the service is still reading disks.</summary>
    private bool Search(SearchJob job, bool repeat)
    {
        NameQuery query = new(job.Text);
        bool onlyApps = job.Kind == ResultKind.App;
        SearchResponse response = onlyApps
            ? new SearchResponse(new int[ResultKinds.Count], Loading: false, "", [])
            : Ask(new SearchRequest(job.Text, job.Reload, job.Folder?.Drive ?? '\0', job.Folder?.Record ?? 0, job.Kind));

        List<ResultRow> files = response.Items.Select(ToRow).ToList();
        List<ResultRow> rows = files;
        bool isRecent = query.IsEmpty && job.Folder is null && job.Kind is null;
        if (isRecent)
        {
            rows = RecentFiles.Get().Select(ToRow).ToList();
        }
        else if (!query.IsEmpty && job.Folder is null && (onlyApps || job.Kind is null))
        {
            var apps = _apps.Search(query);
            response.Counts[(int)ResultKind.App] = apps.Count;
            List<ResultRow> appRows = apps.Take(onlyApps ? int.MaxValue : MaxAppsInAll).Select(ToRow).ToList();

            // An application goes first if any of its words starts with the text, or if it wins on score.
            bool appsFirst = apps.Count > 0
                && (apps[0].Score < 3 * NameQuery.RankStep || response.Items.Count == 0 || apps[0].Score <= response.Items[0].Score);
            rows = appsFirst ? [.. appRows, .. files] : [.. files, .. appRows];
        }

        SearchOutcome outcome = new(job, rows, response.Counts, response.Loading, response.Problem, isRecent, repeat);
        Found?.Invoke(outcome);

        foreach (ResultRow row in rows.Where(r => r.Kind != ResultKind.App))
        {
            if (Volatile.Read(ref _pending) is not null)
                return response.Loading; // something else has already been typed
            row.Details = FileDetails.Read(row.Target);
        }
        if (rows.Count > 0)
            Found?.Invoke(outcome with { IsRepeat = true });
        return response.Loading;
    }

    private ResultRow ToRow(FoundItem item) => new()
    {
        Name = Path.GetFileName(item.Path),
        Folder = Path.GetDirectoryName(item.Path) ?? "",
        Target = item.Path,
        Icon = _icons.ForFile(item.Path, item.Kind == ResultKind.Folder),
        Kind = item.Kind,
    };

    private ResultRow ToRow((string Name, string LaunchName, int Score) app) => new()
    {
        Name = app.Name,
        Folder = "",
        Target = app.LaunchName,
        Icon = _icons.ForApp(app.LaunchName),
        Kind = ResultKind.App,
    };

    private ResultRow ToRow(FileInfo shortcut)
    {
        string name = Path.GetFileNameWithoutExtension(shortcut.Name);
        return new ResultRow
        {
            Name = name,
            Folder = "",
            Target = shortcut.FullName,
            Icon = _icons.ForFile(shortcut.FullName, isFolder: false),
            Kind = ResultKinds.Of(name, isFolder: !name.Contains('.')),
        };
    }

    private void RefreshApps()
    {
        if (DateTime.UtcNow - _appsLoadedAt < CatalogAge)
            return;
        _appsLoadedAt = DateTime.UtcNow;
        try
        {
            _apps.Load();
        }
        catch (Exception e) when (e is COMException or System.Reflection.TargetInvocationException or IOException or UnauthorizedAccessException)
        {
            // Without the application list, files can still be searched.
        }
    }

    private static SearchResponse Ask(SearchRequest request)
    {
        using CancellationTokenSource timeout = new(TimeSpan.FromSeconds(10));
        try
        {
            return Task.Run(async () =>
            {
                using NamedPipeClientStream pipe = new(
                    ".", Protocol.PipeName, PipeDirection.InOut, PipeOptions.Asynchronous, TokenImpersonationLevel.Anonymous);
                await pipe.ConnectAsync(1000, timeout.Token);
                await Protocol.WriteAsync(pipe, request, timeout.Token);
                return await Protocol.ReadResponseAsync(pipe, timeout.Token);
            }).GetAwaiter().GetResult();
        }
        catch (Exception e) when (e is TimeoutException or IOException or UnauthorizedAccessException or OperationCanceledException)
        {
            return new SearchResponse(new int[ResultKinds.Count], Loading: true, "The QuickSearch service is not responding", []);
        }
    }
}
