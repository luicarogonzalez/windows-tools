using System.ComponentModel;
using System.Diagnostics;
using Microsoft.Win32;

namespace QuickSearch;

/// <summary>
/// The search window, laid out like the one in Windows 10: attached to the taskbar, tabs at the top,
/// results on the left, details on the right and the text at the bottom. It lives hidden and appears with Win+S, when
/// typing in the Start menu, with the icon next to the clock or with "Search here". It hides when clicking outside, with Escape or when opening something.
/// </summary>
internal sealed class MainForm : Form
{
    private const int HotKeyId = 1;
    private const int SetCueBanner = 0x1501, ShowWhenFocused = 1;

    private readonly TabStrip _tabs = new() { Dock = DockStyle.Top };
    private readonly Label _scope = new() { Dock = DockStyle.Top, AutoEllipsis = true, Visible = false, Cursor = Cursors.Hand, TextAlign = ContentAlignment.MiddleLeft };
    private readonly ResultPane _results = new() { Dock = DockStyle.Left };
    private readonly DetailPane _details = new() { Dock = DockStyle.Fill };
    private readonly Panel _inputPanel = new() { Dock = DockStyle.Bottom };
    private readonly Font _glyphs = new("Segoe MDL2 Assets", 12f);
    private readonly TextBox _input = new() { BorderStyle = BorderStyle.None, MaxLength = Protocol.MaxQueryLength, Dock = DockStyle.Fill, Font = new Font("Segoe UI", 11.25f) };
    private readonly NotifyIcon _tray = new();
    private readonly System.Windows.Forms.Timer _rest = new() { Interval = 3000 };
    private readonly SearchWorker _worker = new();
    private readonly StartMenuTyping _startMenu = new();
    private readonly uint _taskbarCreated = Native.RegisterWindowMessage("TaskbarCreated");

    private readonly Dictionary<string, List<JumpGroup>> _jumpLists = []; // of the applications chosen since the window was opened

    private FolderScope? _folder;
    private bool _hotKeyReady;
    private bool _isUpToDate; // the results on screen are for what is typed
    private bool _openOnArrival; // Enter was pressed before they arrived

    public MainForm()
    {
        SuspendLayout();
        Text = "QuickSearch";
        Font = new Font("Segoe UI", 9.75f);
        AutoScaleDimensions = new SizeF(96, 96);
        AutoScaleMode = AutoScaleMode.Dpi;
        FormBorderStyle = FormBorderStyle.None;
        StartPosition = FormStartPosition.Manual;
        ShowInTaskbar = false;
        ClientSize = new Size(784, 720);

        _tabs.Height = 48;
        _scope.Height = 26;
        _scope.Padding = new Padding(12, 0, 12, 0);
        _results.Width = 372;
        _inputPanel.Height = 44;
        _inputPanel.Padding = new Padding(48, 11, 12, 2);
        _inputPanel.Controls.Add(_input);
        _inputPanel.Paint += PaintInputPanel;

        // What is added last is laid out first.
        Controls.AddRange([_details, _results, _scope, _tabs, _inputPanel]);
        ResumeLayout();
        ApplyTheme();

        // .NET's PlaceholderText disappears when the box gets the focus, which here is always.
        _input.HandleCreated += (_, _) => Native.SendMessage(_input.Handle, SetCueBanner, ShowWhenFocused, "Type here to search");
        _input.TextChanged += (_, _) => Search();
        _tabs.SelectionChanged += () => Search();
        _scope.Click += (_, _) => SetFolder(null);
        _results.SelectionChanged += ShowDetails;
        _results.Opened += OpenSelected;
        _results.GroupRequested += kind => _tabs.Select(kind);
        _results.MenuRequested += ShowItemMenu;
        _rest.Tick += (_, _) =>
        {
            _rest.Stop();
            Task.Run(Memory.Rest);
        };
        Deactivate += (_, _) => HideWindow();
        SystemEvents.UserPreferenceChanged += OnPreferenceChanged;

        _startMenu.SearchStarted += ContinueFromStart;
        _details.ItemOpened += OpenItem;
        _worker.JumpListRead += (app, groups) => BeginInvoke(() => ShowJumpList(app, groups));
        _worker.Found += outcome => BeginInvoke(() => ShowOutcome(outcome));
        _worker.Start();

        _tray.Icon = Icon.ExtractAssociatedIcon(Environment.ProcessPath!);
        _tray.MouseClick += (_, e) => { if (e.Button == MouseButtons.Left) Open(""); };
        _tray.ContextMenuStrip = new ContextMenuStrip();
        _tray.ContextMenuStrip.Items.Add("Search", null, (_, _) => Open(""));
        _tray.ContextMenuStrip.Items.Add("Read the disks again", null, (_, _) => { Open(""); Search(reload: true); });
        _tray.ContextMenuStrip.Items.Add("Exit", null, (_, _) => Application.Exit());
        _tray.Visible = true;
        _rest.Start();
    }

    protected override CreateParams CreateParams
    {
        get
        {
            const int dropShadow = 0x20000, toolWindow = 0x80;
            CreateParams parameters = base.CreateParams;
            parameters.ClassStyle |= dropShadow;
            parameters.ExStyle |= toolWindow; // does not appear in Alt+Tab
            return parameters;
        }
    }

    /// <param name="folderPath">Folder to search in, or empty to search every drive.</param>
    /// <param name="on">Screen it appears on; if not given, the mouse's.</param>
    public void Open(string folderPath, Screen? on = null)
    {
        FolderScope? folder = folderPath.Length == 0 ? null : FolderScope.Open(folderPath);
        _rest.Stop();
        _jumpLists.Clear();
        _worker.Active = true;

        // At the bottom left, above the taskbar.
        Rectangle screen = (on ?? Screen.FromPoint(Cursor.Position)).WorkingArea;
        Location = screen.Location; // it changes screens first, because that may change the scale
        Height = Math.Min(LogicalToDeviceUnits(720), screen.Height);
        Location = new Point(screen.Left, screen.Bottom - Height);
        Show();
        Activate();
        Native.SetForegroundWindow(Handle);
        _input.Focus();
        _input.SelectAll();

        _folder = folder;
        ShowFolder();
        _tabs.Select(null);
        _tabs.SetStatus(folder is null && folderPath.Length > 0 ? "Cannot search only there: searching everywhere" : "");
        Search();
    }

    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        RegisterHotKey();
    }

    protected override void OnHandleDestroyed(EventArgs e)
    {
        Native.UnregisterHotKey(Handle, HotKeyId);
        base.OnHandleDestroyed(e);
    }

    protected override void WndProc(ref Message m)
    {
        if (m.Msg == Native.WmHotKey)
        {
            if (Visible)
                HideWindow();
            else
                Open("");
        }
        else if (m.Msg == _taskbarCreated)
        {
            RegisterHotKey(); // Explorer restarted and may only now have released Win+S
        }
        base.WndProc(ref m);
    }

    protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
    {
        switch (keyData)
        {
            case Keys.Escape: HideWindow(); return true;
            case Keys.Enter: OpenBest(); return true;
            case Keys.Control | Keys.Enter: ShowSelectedInFolder(); return true;
            case Keys.Control | Keys.Shift | Keys.Enter: OpenSelectedAsAdministrator(); return true;
            case Keys.Down: _results.MoveSelection(1); return true;
            case Keys.Up: _results.MoveSelection(-1); return true;
            case Keys.PageDown: _results.MoveSelection(10); return true;
            case Keys.PageUp: _results.MoveSelection(-10); return true;
            case Keys.Tab: _tabs.SelectNext(1); return true;
            case Keys.Shift | Keys.Tab: _tabs.SelectNext(-1); return true;
            default: return base.ProcessCmdKey(ref msg, keyData);
        }
    }

    protected override void OnFormClosing(FormClosingEventArgs e)
    {
        if (e.CloseReason == CloseReason.UserClosing)
        {
            e.Cancel = true; // Alt+F4 only hides it
            HideWindow();
        }
        base.OnFormClosing(e);
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            SystemEvents.UserPreferenceChanged -= OnPreferenceChanged;
            _startMenu.Dispose();
            _tray.Dispose();
            _rest.Dispose();
        }
        base.Dispose(disposing);
    }

    private void RegisterHotKey()
    {
        _hotKeyReady = _hotKeyReady || Native.RegisterHotKey(Handle, HotKeyId, Native.ModWin | Native.ModNoRepeat, (uint)Keys.S);
        _tray.Text = _hotKeyReady ? "QuickSearch (Win+S)" : "QuickSearch: Win+S starts working the next time you sign in";
    }

    private void ContinueFromStart(Screen screen)
    {
        _input.Clear();
        Native.AllowTakingForeground();
        Open("", screen);

        // As keys and not as letters, so that Windows applies the keyboard's language and combines accents.
        const int keyDown = 0x0100;
        foreach (var (key, scanCode) in _startMenu.TakeTyped())
            Native.PostMessage(_input.Handle, keyDown, (nint)key, (nint)(1 | (scanCode << 16)));
    }

    private void HideWindow()
    {
        if (!Visible)
            return;
        _worker.Active = false;
        _openOnArrival = false;
        Hide();
        _rest.Start();
    }

    private void Search(bool reload = false)
    {
        _isUpToDate = _openOnArrival = false;
        _worker.Post(new SearchJob(_input.Text, _folder, _tabs.Selected, reload));
    }

    /// <summary>
    /// Enter. Fast typists press it while the results for the first letters are still showing: opening one of those would
    /// open something else, so it waits for the results of what was typed.
    /// </summary>
    private void OpenBest()
    {
        if (_isUpToDate)
            OpenSelected();
        else
            _openOnArrival = true;
    }

    private void SetFolder(FolderScope? folder)
    {
        _folder = folder;
        ShowFolder();
        _input.Focus();
        Search();
    }

    private void ShowFolder()
    {
        _scope.Visible = _folder is not null;
        _scope.Text = _folder is null ? "" : $"Only in {_folder.Path}   ✕";
    }

    private void ShowOutcome(SearchOutcome outcome)
    {
        if (outcome.Job.Text != _input.Text || outcome.Job.Folder != _folder || outcome.Job.Kind != _tabs.Selected)
            return; // something else has already been asked for

        _results.SetResults(outcome, outcome.Job.Kind, keepSelection: outcome.IsRepeat);
        _tabs.SetStatus(
            outcome.Problem.Length > 0 ? outcome.Problem
            : outcome.Loading ? "Reading disks…"
            : outcome.Rows.Count == 0 && outcome.Job.Text.Trim().Length > 0 ? "No results"
            : "");

        _isUpToDate = true;
        if (_openOnArrival)
        {
            _openOnArrival = false;
            OpenSelected();
        }
    }

    private void ShowDetails()
    {
        ResultRow? row = _results.Selected;
        List<JumpGroup>? groups = null;
        if (row is { Kind: ResultKind.App } && !_jumpLists.TryGetValue(row.Target, out groups))
            _worker.PostApp(row.Target); // it is shown when it arrives
        _details.Show(row, row is null ? [] : GetActions(row), groups ?? []);
    }

    private void ShowJumpList(string app, List<JumpGroup> groups)
    {
        _jumpLists[app] = groups;
        if (groups.Count > 0 && _results.Selected?.Target == app)
            ShowDetails();
    }

    private void OpenItem(JumpItem item)
    {
        if (item.Arguments.Length == 0 && OwnTaskbar.Open(item.File))
            HideWindow();
        else
            Launch(item.File, item.Arguments, folder: item.Folder);
    }

    private List<ResultAction> GetActions(ResultRow row)
    {
        List<ResultAction> actions = [new("\uE8A7", "Open", OpenSelected)];
        if (row.CanElevate)
            actions.Add(new("\uE7EF", "Run as administrator", OpenSelectedAsAdministrator));
        if (row.Folder.Length > 0)
        {
            actions.Add(new("\uE838", "Open file location", ShowSelectedInFolder));
            actions.Add(new("\uE8C8", "Copy path", () => Clipboard.SetText(row.Target)));
        }
        return actions;
    }

    private void OpenSelected()
    {
        if (_results.Selected is not { } row)
            return;
        if (OwnTaskbar.Open(row.Target))
            HideWindow();
        else if (row.Target.StartsWith(AppCatalog.LaunchPrefix, StringComparison.Ordinal))
            Launch("explorer.exe", row.Target);
        else
            Launch(row.Target);
    }

    private void OpenSelectedAsAdministrator()
    {
        if (_results.Selected is { CanElevate: true } row)
            Launch(row.Target, verb: "runas");
    }

    private void ShowSelectedInFolder()
    {
        if (_results.Selected is { Folder.Length: > 0 } row)
            Launch("explorer.exe", $"/select,\"{row.Target}\"");
    }

    private void Launch(string file, string arguments = "", string verb = "", string folder = "")
    {
        try
        {
            using Process? process = Process.Start(new ProcessStartInfo(file, arguments)
            {
                UseShellExecute = true,
                Verb = verb,
                WorkingDirectory = Directory.Exists(folder) ? folder : Path.IsPathFullyQualified(file) ? Path.GetDirectoryName(file) ?? "" : "",
            });
            HideWindow();
        }
        catch (Exception e) when (e is Win32Exception or FileNotFoundException)
        {
            const int cancelled = 1223; // the person dismissed the Windows prompt
            if ((e as Win32Exception)?.NativeErrorCode != cancelled)
                _tabs.SetStatus($"Could not open: {e.Message}");
        }
    }

    private void ShowItemMenu(Point location)
    {
        if (_results.Selected is not { } row)
            return;

        ContextMenuStrip menu = new();
        foreach (ResultAction action in GetActions(row))
            menu.Items.Add(action.Text, null, (_, _) => action.Run());
        menu.Closed += (_, _) => BeginInvoke(menu.Dispose);
        menu.Show(_results, location);
    }

    private void PaintInputPanel(object? sender, PaintEventArgs e)
    {
        Theme theme = Theme.Current;
        using Pen border = new(theme.Accent, LogicalToDeviceUnits(2)) { Alignment = System.Drawing.Drawing2D.PenAlignment.Inset };
        e.Graphics.DrawRectangle(border, 0, 0, _inputPanel.Width, _inputPanel.Height);
        TextRenderer.DrawText(e.Graphics, "\uE721", _glyphs, new Rectangle(0, 0, _inputPanel.Padding.Left, _inputPanel.Height), theme.Dim,
            TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
    }

    private void OnPreferenceChanged(object sender, UserPreferenceChangedEventArgs e)
    {
        if (e.Category is UserPreferenceCategory.General or UserPreferenceCategory.Color)
            ApplyTheme();
    }

    private void ApplyTheme()
    {
        Theme theme = Theme.Load();
        BackColor = _scope.BackColor = theme.Background;
        _scope.ForeColor = theme.AccentText;
        _inputPanel.BackColor = _input.BackColor = theme.Card;
        _input.ForeColor = theme.Text;
        Invalidate(invalidateChildren: true);
    }
}
