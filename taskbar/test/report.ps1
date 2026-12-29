<#
Runs by itself when signing in to the TaskbarTest account (created by account.ps1).

First sign-in, with Explorer: measures its memory and offers to activate the taskbar. Second sign-in, with the taskbar: measures
the same and tests what can only be seen without Explorer (wallpaper, real shortcuts, Settings, notifications).
The results are left in C:\Users\Public\Taskbar.
#>
param([switch]$FunctionsOnly) # to check this file without running the tests
$ErrorActionPreference = 'Stop'

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public class Window { public IntPtr Handle; public string Class, Title; public int Process, Left, Top, Right, Bottom; public bool Cloaked, Minimized; }
public class ProcessMemory { public string Name; public int Id, Session; public double InUse, Committed; }

public static class Native
{
    delegate bool EnumProc(IntPtr window, IntPtr data);
    struct Rect { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc callback, IntPtr data);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] static extern bool IsIconic(IntPtr window);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr window, out Rect area);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr window, StringBuilder text, int length);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr window, StringBuilder text, int length);
    [DllImport("user32.dll")] static extern int GetWindowThreadProcessId(IntPtr window, out int process);
    [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr window, int attribute, out int value, int size);
    [DllImport("user32.dll")] static extern void keybd_event(byte key, byte scan, uint flags, IntPtr extra);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool SystemParametersInfo(uint action, uint number, string text, uint flags);
    [DllImport("ntdll.dll")] static extern int NtQuerySystemInformation(int kind, IntPtr buffer, int size, out int needed);
    [DllImport("user32.dll")] public static extern IntPtr GetShellWindow();
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr window);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window, uint message, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();

    public static Window Describe(IntPtr handle)
    {
        var name = new StringBuilder(256); var title = new StringBuilder(256);
        GetClassName(handle, name, 256); GetWindowText(handle, title, 256);
        int process, cloaked; GetWindowThreadProcessId(handle, out process); DwmGetWindowAttribute(handle, 14, out cloaked, 4);
        Rect area; GetWindowRect(handle, out area);
        return new Window { Handle = handle, Class = name.ToString(), Title = title.ToString(), Process = process, Cloaked = cloaked != 0, Minimized = IsIconic(handle),
                            Left = area.Left, Top = area.Top, Right = area.Right, Bottom = area.Bottom };
    }

    public static List<Window> Windows()
    {
        var all = new List<Window>();
        EnumWindows((handle, data) => { if (IsWindowVisible(handle)) all.Add(Describe(handle)); return true; }, IntPtr.Zero);
        return all;
    }

    public static void Keys(params byte[] keys)
    {
        foreach (byte key in keys) keybd_event(key, 0, Extended(key), IntPtr.Zero);
        System.Threading.Thread.Sleep(40);
        for (int i = keys.Length - 1; i >= 0; i--) keybd_event(keys[i], 0, Extended(keys[i]) | 2, IntPtr.Zero);
    }
    static uint Extended(byte key) { return key == 0x5B || (key >= 0x21 && key <= 0x2E) ? 1u : 0u; }

    public static bool SetWallpaper(string path) { return SystemParametersInfo(0x14, 0, path, 2); }

    /// In use: the physical memory only that process takes up, the "Memory" column in Task Manager.
    public static List<ProcessMemory> Memory()
    {
        int size = 1 << 20, needed;
        IntPtr buffer = Marshal.AllocHGlobal(size);
        while (NtQuerySystemInformation(5, buffer, size, out needed) != 0) { Marshal.FreeHGlobal(buffer); size = needed + (1 << 16); buffer = Marshal.AllocHGlobal(size); }
        var all = new List<ProcessMemory>();
        for (IntPtr item = buffer; ; item += Marshal.ReadInt32(item))
        {
            IntPtr name = Marshal.ReadIntPtr(item, 64);
            all.Add(new ProcessMemory { Name = name == IntPtr.Zero ? "Idle" : Marshal.PtrToStringUni(name, Marshal.ReadInt16(item, 56) / 2), Id = (int)Marshal.ReadIntPtr(item, 80),
                                        Session = Marshal.ReadInt32(item, 100), InUse = Marshal.ReadInt64(item, 8) / 1048576.0, Committed = Marshal.ReadInt64(item, 200) / 1048576.0 });
            if (Marshal.ReadInt32(item) == 0) break;
        }
        Marshal.FreeHGlobal(buffer);
        return all;
    }
}
'@
[Native]::SetProcessDPIAware() | Out-Null

$session = (Get-Process -Id $PID).SessionId
$folder = Join-Path $env:PUBLIC 'Taskbar'
$guardian = Join-Path $env:ProgramFiles 'Taskbar\Guardian.exe'
$result = [ordered]@{}
$Win = 0x5B; $Shift = 0x10; $Escape = 0x1B; $LeftArrow = 0x25

function Wait-Seconds([double]$seconds) {
    $end = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $end) { [Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 50 } # so that the sign responds
}

function Wait-Window([scriptblock]$condition, [double]$seconds = 5) {
    $start = Get-Date
    do {
        $window = [Native]::Windows() | Where-Object { -not $_.Cloaked } | Where-Object $condition | Select-Object -First 1
        if ($window) { return $window | Add-Member Wait ([int]((Get-Date) - $start).TotalMilliseconds) -PassThru }
        Wait-Seconds 0.1
    } while (((Get-Date) - $start).TotalSeconds -lt $seconds)
}

function Close-Window($window) { if ($window) { [Native]::PostMessage($window.Handle, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null; Wait-Seconds 0.8 } }
function Get-ProcessName([int]$id) { (Get-Process -Id $id -ErrorAction SilentlyContinue).Name }

function Format-Window($window) {
    if (-not $window) { return 'did not appear' }
    '"{0}" [{1}] from {2}, after {3} ms, at {4},{5} {6}x{7}' -f $window.Title, $window.Class, (Get-ProcessName $window.Process), $window.Wait,
        $window.Left, $window.Top, ($window.Right - $window.Left), ($window.Bottom - $window.Top)
}

<# The memory of this session's programs, not counting the ones that are part of the measurement. #>
function Measure-Session {
    $processes = [Native]::Memory() | Where-Object { $_.Session -eq $session -and $_.Id -ne $PID -and $_.Name -notin 'powershell.exe', 'conhost.exe', 'csc.exe' }
    $details = foreach ($group in $processes | Group-Object Name) {
        [pscustomobject]@{ Program = $group.Name; Count = $group.Count
            InUse = [math]::Round(($group.Group | Measure-Object InUse -Sum).Sum, 1); Committed = [math]::Round(($group.Group | Measure-Object Committed -Sum).Sum, 1) }
    }
    [ordered]@{ InUse = [math]::Round(($processes | Measure-Object InUse -Sum).Sum, 1); Committed = [math]::Round(($processes | Measure-Object Committed -Sum).Sum, 1)
        Details = @($details | Sort-Object InUse -Descending) }
}

function Save-Screen([string]$name) {
    $area = [Windows.Forms.SystemInformation]::VirtualScreen
    $image = New-Object Drawing.Bitmap $area.Width, $area.Height
    $canvas = [Drawing.Graphics]::FromImage($image)
    try {
        $canvas.CopyFromScreen($area.Location, [Drawing.Point]::Empty, $area.Size)
        $image.Save((Join-Path $folder "$name.png"))
        $sides = foreach ($screen in [Windows.Forms.Screen]::AllScreens) {
            $color = $image.GetPixel($screen.Bounds.X - $area.X + 300, $screen.Bounds.Y - $area.Y + 700)
            '{0}: {1},{2},{3}' -f $screen.DeviceName, $color.R, $color.G, $color.B
        }
        return $sides -join ' | '
    }
    catch { return "no screenshot: $($_.Exception.Message)" } # not worth losing the rest of the test over this
    finally { $canvas.Dispose(); $image.Dispose() }
}

function Save-Result([string]$name) { $result | ConvertTo-Json -Depth 6 | Set-Content (Join-Path $folder "$name.json") -Encoding utf8 }

<# Runs a test and records what it returns. If one fails, the others go on. #>
function Test-Step([string]$name, [scriptblock]$test) {
    $script:step++
    $sign.Controls[0].Text = "Automatic test, step $step of $steps.`nDo not touch anything yet."
    [Windows.Forms.Application]::DoEvents()
    try { $result[$name] = & $test } catch { $result[$name] = "ERROR: $_ ($($_.InvocationInfo.ScriptLineNumber))" }
    Save-Result 'with-taskbar'
}

function Show-Sign([string]$text) {
    $script:sign = New-Object Windows.Forms.Form -Property @{ FormBorderStyle = 'None'; ShowInTaskbar = $false; TopMost = $true; StartPosition = 'Manual'
        BackColor = 'Black'; Size = '420,70'; Location = "$([int]([Windows.Forms.Screen]::PrimaryScreen.Bounds.Width / 2 - 210)),0" }
    $font = New-Object Drawing.Font 'Segoe UI', 11
    $sign.Controls.Add((New-Object Windows.Forms.Label -Property @{ Dock = 'Fill'; TextAlign = 'MiddleCenter'; ForeColor = 'White'; Font = $font; Text = $text }))
    $previous = [Native]::GetForegroundWindow()
    $sign.Show()
    [Native]::SetForegroundWindow($previous) | Out-Null
    [Windows.Forms.Application]::DoEvents()
}

function Send-Toast {
    [void][Windows.UI.Notifications.ToastNotificationManager, Windows.UI.Notifications, ContentType = WindowsRuntime]
    [void][Windows.Data.Xml.Dom.XmlDocument, Windows.Data.Xml.Dom.XmlDocument, ContentType = WindowsRuntime]
    $text = New-Object Windows.Data.Xml.Dom.XmlDocument
    $text.LoadXml('<toast><visual><binding template="ToastGeneric"><text>Taskbar test</text><text>This is what a notification looks like.</text></binding></visual></toast>')
    $notifier = [Windows.UI.Notifications.ToastNotificationManager]::CreateToastNotifier('{1AC14E77-02E7-4E5D-B744-2EB1AE5198B7}\WindowsPowerShell\v1.0\powershell.exe')
    if (-not $FunctionsOnly) { $notifier.Show((New-Object Windows.UI.Notifications.ToastNotification $text)) }
    "$($notifier.Setting)"
}

<# What depends on Store apps being able to open. #>
function Test-StoreApps([string]$screenshot) {
    $data = [ordered]@{}
    Start-Process 'ms-settings:about'
    $window = Wait-Window { $_.Class -eq 'ApplicationFrameWindow' } 12
    Wait-Seconds 4 # it may appear and get stuck on the loading screen: the screenshot shows it
    $data.Settings = Format-Window $window
    Save-Screen "$screenshot-settings" | Out-Null
    Close-Window $window

    $data.NotificationAllowed = Send-Toast
    $window = Wait-Window { $_.Class -eq 'Windows.UI.Core.CoreWindow' -and (Get-ProcessName $_.Process) -eq 'ShellExperienceHost' } 6
    $data.Notification = Format-Window $window
    Save-Screen "$screenshot-notification" | Out-Null

    [Native]::Keys($Win, $Shift, [byte][char]'S')
    $window = Wait-Window { (Get-ProcessName $_.Process) -match 'ScreenClipping|ScreenSketch|SnippingTool' } 4
    $data.Snip = Format-Window $window
    [Native]::Keys($Escape)
    Wait-Seconds 1
    $data
}

if ($FunctionsOnly) { return }

# ShellAppRuntime may open the startup programs again, and this is one of them.
$single = New-Object Threading.Mutex $false, 'Local\TaskbarReport'
if (-not $single.WaitOne(0)) { return }

$withTaskbar = [bool](Get-Process Guardian -ErrorAction SilentlyContinue | Where-Object SessionId -eq $session)
$result.Start = [ordered]@{ Report = "$(Get-Date -Format o)" }
foreach ($name in 'dwm', 'userinit', 'explorer', 'Guardian', 'Taskbar', 'sihost') {
    $process = Get-Process $name -ErrorAction SilentlyContinue | Where-Object SessionId -eq $session | Sort-Object Id | Select-Object -First 1
    if ($process) { $result.Start.$name = try { "$($process.StartTime.ToString('o'))" } catch { 'not allowed to see it' } }
}

if (-not $withTaskbar) {
    if (Test-Path "$folder\with-explorer.json") { return } # already measured, and the user went back to Explorer on purpose
    Show-Sign "Measuring the Windows taskbar: it takes a minute and a half.`nDo not open anything yet."
    Wait-Seconds 90
    $result.Memory = Measure-Session
    $result.Screen = Save-Screen 'with-explorer'
    Save-Result 'with-explorer'
    $sign.Close()
    Start-Process $guardian '--activate'
    return
}

$step = 0; $steps = 9
Show-Sign 'Automatic taskbar test: it takes about three minutes.'
Test-Step 'ScreenAtSignIn' { Save-Screen '1-at-sign-in' }
Test-Step 'Memory' { Wait-Seconds 60; Measure-Session }

Test-Step 'Wallpaper' {
    $path = (Get-ItemProperty 'HKCU:\Control Panel\Desktop').WallPaper
    $applied = [Native]::SetWallpaper($path)
    Wait-Seconds 1.5
    [ordered]@{ Path = $path; Applied = $applied; After = Save-Screen '2-wallpaper' }
}

Test-Step 'Shortcuts' {
    $data = [ordered]@{}
    [Native]::Keys($Win, [byte][char]'R'); $window = Wait-Window { $_.Class -eq '#32770' }; $data.WinR = Format-Window $window; Save-Screen '3-run' | Out-Null; Close-Window $window
    [Native]::Keys($Win); $window = Wait-Window { $_.Class -eq '#32768' }; $data.Win = Format-Window $window; Save-Screen '4-start' | Out-Null; [Native]::Keys($Escape); Wait-Seconds 0.5
    [Native]::Keys($Win, [byte][char]'X'); $window = Wait-Window { $_.Class -eq '#32768' }; $data.WinX = Format-Window $window; [Native]::Keys($Escape); Wait-Seconds 0.5

    Start-Process notepad.exe
    $notepad = Wait-Window { $_.Class -eq 'Notepad' }
    $data.Notepad = Format-Window $notepad
    [Native]::SetForegroundWindow($notepad.Handle) | Out-Null; Wait-Seconds 0.5
    [Native]::Keys($Win, $LeftArrow); Wait-Seconds 0.8; $data.WinLeft = Format-Window ([Native]::Describe($notepad.Handle))
    [Native]::Keys($Win, [byte][char]'D'); Wait-Seconds 1.2; $data.WinDMinimizes = [Native]::Describe($notepad.Handle).Minimized
    Save-Screen '5-desktop' | Out-Null
    [Native]::Keys($Win, [byte][char]'D'); Wait-Seconds 1.2; $data.WinDRestores = -not [Native]::Describe($notepad.Handle).Minimized
    [Native]::SetForegroundWindow($notepad.Handle) | Out-Null; Wait-Seconds 0.3
    [Native]::Keys(0x11, [byte][char]'O'); $window = Wait-Window { $_.Class -eq '#32770' } 8; $data.OpenDialog = Format-Window $window; Close-Window $window
    Close-Window $notepad
    $data
}

Test-Step 'Folders' {
    $data = [ordered]@{}
    [Native]::Keys($Win, [byte][char]'E')
    $window = Wait-Window { $_.Class -eq 'CabinetWClass' } 10
    $data.WinE = Format-Window $window
    Wait-Seconds 3
    $data.WindowsTaskbars = @([Native]::Windows() | Where-Object { $_.Class -in 'Shell_TrayWnd', 'Progman' } | ForEach-Object { "$($_.Class) from $(Get-ProcessName $_.Process)" })
    $data.MemoryWithOneFolder = @((Measure-Session).Details | Where-Object Program -eq 'explorer.exe')
    Save-Screen '6-folder' | Out-Null
    Close-Window $window
    Wait-Seconds 15
    $data.MemoryAfterClosingIt = @((Measure-Session).Details | Where-Object Program -eq 'explorer.exe')
    $data
}

Test-Step 'StoreWithoutHost' { Test-StoreApps '7-without-host' }

Test-Step 'StoreWithHost' {
    # The part of Windows that serves Store apps when Explorer is not there.
    $before = (Measure-Session).Details
    Start-Process "$env:SystemRoot\System32\ShellAppRuntime.exe"
    Wait-Seconds 12
    $data = [ordered]@{ ShellWindow = Format-Window ([Native]::Describe([Native]::GetShellWindow())) }
    $data.Tests = Test-StoreApps '8-with-host'
    Wait-Seconds 10
    $after = Measure-Session
    $data.Changes = @($after.Details | ForEach-Object {
        $current = $_; $previous = ($before | Where-Object Program -eq $current.Program).InUse
        if ([math]::Abs($current.InUse - $previous) -ge 1) { '{0}: {1} -> {2} MB' -f $current.Program, [double]$previous, $current.InUse }
    })
    $data.InUse = $after.InUse
    $data.TaskbarVisible = Format-Window (Wait-Window { $_.Class -eq 'TaskbarWindow' } 1)
    $data
}

Test-Step 'StoreAfterClosingHost' {
    Get-Process ShellAppRuntime -ErrorAction SilentlyContinue | Where-Object SessionId -eq $session | Stop-Process -Force
    Wait-Seconds 3
    $data = Test-StoreApps '9-without-host-again'
    $data.InUse = (Measure-Session).InUse
    $data
}

Test-Step 'End' {
    [ordered]@{ Guardian = @(Get-Content "$env:ProgramData\Taskbar\guardian-$env:USERNAME.txt" -ErrorAction SilentlyContinue)
        Errors = @(Get-WinEvent -FilterHashtable @{ LogName = 'Application'; Level = 1, 2; StartTime = (Get-Date).AddMinutes(-6) } -MaxEvents 15 -ErrorAction SilentlyContinue |
            ForEach-Object { "$($_.TimeCreated.ToString('HH:mm:ss')) $($_.ProviderName) $($_.Id): $(($_.Message -split "`n")[0])" }) }
}

$sign.Close()
[Windows.Forms.MessageBox]::Show("Done: the automatic test has finished.`n`nYou can now use this session as you like. To leave: right-click Start > Shut down or sign out > Sign out.",
    'Taskbar', 'OK', 'Information', 'Button1', 'ServiceNotification') | Out-Null
