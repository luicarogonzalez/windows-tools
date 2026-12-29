# Marginal Gains

Small native replacements for parts of Windows 10 that sit in memory all day. Most of them save little on their own; the point is that they add up.

| Tool | Replaces | Written in |
| --- | --- | --- |
| [Taskbar](taskbar/) | The Windows taskbar and, if you activate it, Explorer as the desktop | C++ / Win32 |
| [QuickSearch](search/) | Windows Search (Win+S and typing in Start) | C# / .NET 9 |
| [Calculator](calculator/) | The Windows calculator | C++ / Win32 |
| [Flowrate](flowrate/) | NZXT CAM, for the Kraken Z coolers | C++ / Win32 |

Each tool is independent. Install only the ones you want.

## Memory, before and after

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/memory-dark.svg">
  <img src="docs/memory-light.svg" alt="Memory used by each original and by its replacement. The table below has the same figures.">
</picture>

| Before | After | In RAM, MB | Reserved, MB |
| --- | --- | --- | --- |
| NZXT CAM | Flowrate | 189 → 2 | 764 → 3 |
| Windows Search | QuickSearch | 0.2 → 12 | 234 → 72 |
| Explorer and the Start menu | Taskbar | 113 → 14 | 191 → 22 |
| Touch keyboard | Nothing, it is blocked | 14 → 0 | 54 → 0 |
| **Total** | | **316 → 27** | **1,243 → 96** |
| **Total without the cooler** | | **127 → 25** | **479 → 93** |

- **In RAM** is the physical memory that only that program uses, the "Memory" column of Task Manager. **Reserved** is everything it has asked Windows for, in RAM or not.
- **QuickSearch uses slightly more RAM than what it replaces.** Windows suspends its own search while nobody is searching and takes its RAM back. QuickSearch wakes up to keep its index up to date, and moves between 4 and 34 MB. The saving is in reserved memory.
- **More than half of the saving is NZXT CAM.** Without a Kraken cooler, look at the last row.
- The figures come from one Windows 10 22H2 computer with 32 GB of RAM, in December 2026. Each original was measured once, on the last day it was in use. The replacements were measured together, during three minutes, with their windows closed. Totals are rounded separately.

[How the memory was saved](docs/how-the-memory-was-saved.md) explains where it was going and what changed in each case. The figures and the script that takes them are in [measurements](measurements/).

## Before you install

- **There are no binaries.** Every `install.ps1` builds from source on your machine.
- **These tools change how Windows works.** Taskbar can replace Explorer as your shell, and some scripts turn off parts of Windows through the registry. Every change has a script that undoes it, listed below.
- **They rely on undocumented Windows functions.** They were written for and tested on Windows 10 22H2, 64-bit. Windows 11 is untested.

You need:

- Visual Studio 2022 or its Build Tools, with the C++ workload, for Taskbar, Calculator and Flowrate.
- The .NET 9 SDK for QuickSearch.

Run the scripts from a normal PowerShell window, not an elevated one. They ask for administrator rights only for the steps that need them. If Windows blocks scripts, run this first; it only affects that window:

```powershell
Set-ExecutionPolicy -Scope Process Bypass
```

## Taskbar

It looks and behaves like the Windows 10 taskbar: pinned programs, window thumbnails, tray icons and calendar, on every monitor. Once it replaces Explorer it also takes over the desktop icons, the volume, network, Bluetooth and USB icons, tray notifications, and shortcuts such as Win+number and Win+arrows.

```powershell
.\taskbar\install.ps1
```

That only copies it to Program Files. To replace Explorer from your next sign-in, for your account only:

```powershell
& "$env:ProgramFiles\Taskbar\Guardian.exe" --activate
```

Guardian opens the taskbar at sign-in and reopens it if it crashes. After three crashes in one minute it gives up and brings Explorer back.

**To go back to Explorer**, use any of these:

- Right-click the taskbar and choose **Go back to the Windows taskbar**.
- Press Ctrl+Alt+Shift+E, which works even if the taskbar is frozen.
- Run `& "$env:ProgramFiles\Taskbar\Guardian.exe" --restore`.

Things to know when Explorer is not the shell:

- There is no Start menu. The Windows key opens QuickSearch if it is running, or a small system menu if it is not.
- Store apps need a Windows component that Explorer normally starts. Taskbar starts it when you open one of those apps and stops it after the last one closes. It uses up to 100 MB while it runs.
- A new wallpaper may not show up until you go back to Explorer, because the Windows function that reads it belongs to Explorer.
- The lock screen can get stuck. `lock-screen.ps1 -Remove` skips it and goes straight to the sign-in screen; `-Restore` brings it back.

To try all this without touching your own account, `test\account.ps1 -Create` makes a separate local account that measures and tests the taskbar when you sign in to it. The account has no password, so delete it with `-Delete` when you finish.

`touch-keyboard.ps1 -Block` is optional and stops the touch keyboard process. It also disables the emoji panel (Win+period) and clipboard history (Win+V). Undo it with `-Restore`.

## QuickSearch

It finds files on all your NTFS drives as you type, along with applications and recent files. A Windows service reads the drive's file table directly, keeps the names compressed in memory and follows changes as they happen. It indexes names, not contents.

```powershell
.\search\install.ps1
```

- **Win+S** opens it, once you have signed out and back in. Typing with the Start menu open works too.
- `*` and `?` match against the whole name, as in `*.pdf`.
- Right-click a folder and choose **Search here** to search only inside it.

The service runs with administrator rights because reading the file table requires them. It only reads, only answers the user who installed it, and does not accept network connections.

To stop Windows Search from running as well, use `windows-search.ps1 -Block`. `-Restore` undoes it.

## Calculator

You type the whole expression and correct it like any other text. It works with decimal numbers of at least 55 digits, so `0.1 + 0.2` is exactly `0.3`. It has a history, memory and scientific functions.

```powershell
.\calculator\install.ps1
```

This **uninstalls the Windows calculator** for your user and takes over `calc` and the calculator key. `uninstall.ps1` puts the original back.

## Flowrate

It controls the pump, fans, lights and round screen of an NZXT Kraken Z, and shows temperatures, load and clocks. Profiles can switch by themselves when a game opens.

```powershell
.\flowrate\install.ps1 -CloseCam -WithPawnIO
```

- `-CloseCam` closes NZXT CAM and stops it from starting. Both programs cannot control the cooler at the same time.
- `-WithPawnIO` installs the PawnIO driver through winget (`namazso.PawnIO`). It is needed only to read the CPU temperature. That reading supports Ryzen processors.
- The installer imports your curves, lights and images from CAM.
- Once you know it works, `remove-cam.ps1` uninstalls CAM. It first checks that the Kraken responds to Flowrate.

It supports only the Kraken Z with USB ID `1e71:3008`.

**Keep an eye on your temperatures after installing it.** Whatever the settings, the pump is told to run at 100% when the liquid reaches 59 °C, and it applies that by itself even if Flowrate is closed.

## Uninstalling

Every tool has an `uninstall.ps1` that removes it and restores what it replaced. Two leftovers to know about:

- Flowrate keeps your settings and images unless you pass `-DeleteSettings`, and never removes PawnIO, because other programs may use it.
- Changes made with `lock-screen.ps1` and `touch-keyboard.ps1` stay until you run them with `-Restore`.

## Building and testing

`build.ps1` in `taskbar`, `calculator` and `flowrate` compiles into `out\` and runs the tests. Nothing gets installed.

QuickSearch builds with `dotnet publish`. Its engine also works from a console, and can check its index against what Windows sees:

```powershell
QuickSearchEngine verify C:
```

## Credits

- The Kraken protocol is the one documented by the [liquidctl](https://github.com/liquidctl/liquidctl) project. The table of light speeds in `flowrate/kraken.cpp` comes from its code, which is under the GPL 3.0 or later.
- The CPU temperature is read with PawnIO and its [official Ryzen module](https://github.com/namazso/PawnIO.Modules), included unmodified under the LGPL 2.1. See [flowrate/pawnio](flowrate/pawnio/).

This project is not affiliated with Microsoft or NZXT.

## License

[GNU General Public License, version 3](LICENSE) or, at your option, any later version. The PawnIO module keeps [its own license](flowrate/pawnio/LICENSE.txt).
