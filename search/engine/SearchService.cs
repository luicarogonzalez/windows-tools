using System.Diagnostics;
using System.Security.Principal;
using System.ServiceProcess;

namespace QuickSearch;

/// <summary>The engine as a Windows service: starts with the computer, without a window.</summary>
internal sealed class SearchService : ServiceBase
{
    private readonly IndexServer _server;

    private SearchService(SecurityIdentifier user)
    {
        ServiceName = "QuickSearch";
        _server = new IndexServer(user, message => EventLog.WriteEntry(message, EventLogEntryType.Warning));
    }

    /// <param name="userSid">The user allowed to search, in the form S-1-5-21-…</param>
    public static int Run(string userSid)
    {
        SecurityIdentifier user = new(userSid);
        if (!Environment.UserInteractive)
        {
            Run(new SearchService(user));
            return 0;
        }

        // From a console, to try it without installing.
        using IndexServer server = new(user, Console.Error.WriteLine);
        server.Start();
        Console.WriteLine("Answering searches. Press Enter to stop.");
        Console.ReadLine();
        return 0;
    }

    protected override void OnStart(string[] args) => _server.Start();

    protected override void OnStop() => _server.Dispose();
}
