using System.Diagnostics;
using System.IO.Pipes;

namespace QuickSearch;

/// <summary>
/// There is only one window per session. If it is already open, later runs (for example "Search
/// here" on a folder) pass their request to it and end.
/// </summary>
internal static class Program
{
    private const string StartHidden = "--hidden", Quit = "--exit";

    private static readonly string PipeName = $"QuickSearch-{Process.GetCurrentProcess().SessionId}";

    [STAThread]
    private static int Main(string[] args)
    {
        string message = string.Join(' ', args);
        using Mutex mutex = new(true, @"Local\QuickSearch", out bool isFirst);
        if (!isFirst)
            return message == StartHidden || Send(message) ? 0 : 1;
        if (message == Quit)
            return 0;

        ApplicationConfiguration.Initialize();
        using MainForm form = new();
        _ = form.Handle; // creates the window without showing it, so that it receives Win+S
        Thread listener = new(() => Listen(form)) { IsBackground = true, Name = "Other instances" };
        listener.Start();

        if (message != StartHidden)
            form.BeginInvoke(() => Handle(form, message));
        Application.Run();
        return 0;
    }

    private static void Handle(MainForm form, string message)
    {
        if (message == Quit)
            Application.Exit();
        else
            form.Open(message);
    }

    private static bool Send(string message)
    {
        Native.AllowSetForegroundWindow(-1);
        try
        {
            using NamedPipeClientStream pipe = new(".", PipeName, PipeDirection.Out, PipeOptions.CurrentUserOnly);
            pipe.Connect(3000);
            using StreamWriter writer = new(pipe);
            writer.Write(message);
            return true;
        }
        catch (Exception e) when (e is TimeoutException or IOException or UnauthorizedAccessException)
        {
            return false;
        }
    }

    private static void Listen(MainForm form)
    {
        using NamedPipeServerStream pipe = new(PipeName, PipeDirection.In, 1, PipeTransmissionMode.Byte, PipeOptions.CurrentUserOnly);
        while (true)
        {
            try
            {
                pipe.WaitForConnection();
                using StreamReader reader = new(pipe, leaveOpen: true);
                string message = reader.ReadToEnd();
                form.BeginInvoke(() => Handle(form, message));
            }
            catch (IOException)
            {
                // The other instance closed before it finished writing.
            }
            pipe.Disconnect();
        }
    }
}
