# How the memory was saved

Windows 10 keeps several programs loaded all day that spend most of their time doing nothing. Each tool in this repository replaces one of them with a smaller program that sleeps until it is needed. This page explains where the memory was going, what was changed, and what each change cost.

## Results

| Before | After | In RAM, MB | Reserved, MB |
| --- | --- | --- | --- |
| NZXT CAM | Flowrate, window closed | 189 → 2 | 764 → 3 |
| Windows Search | QuickSearch | 0.2 → 12 (4 to 34) | 234 → 72 (69 to 86) |
| Explorer as the desktop, and the Start menu | Taskbar | 113 → 14 | 191 → 22 |
| Touch keyboard | Nothing, it is blocked | 14 → 0 | 54 → 0 |
| **Total** | | **316 → 27** | **1,243 → 96** |
| Windows calculator, each open window | Calculator | not measured → 1 | 70 → 2 |

- **In RAM** is the physical memory that only that program uses. It is the "Memory" column of Task Manager.
- **Reserved** is the memory a program has asked Windows for, whether or not it is in RAM at that moment.
- The calculator is not in the total because it is not always open.

**More than half of the saving is NZXT CAM.** Without a Kraken cooler it is much smaller: from 127 to 25 MB in RAM, and from 479 to 93 MB reserved.

**QuickSearch is the exception.** Windows suspends its own search while nobody is searching and takes back nearly all of its RAM. QuickSearch wakes up to keep its index up to date, so it reserves less but takes up slightly more RAM.

### How it was measured

Both sides were read from the same Windows counters, on one Windows 10 22H2 desktop with 32 GB of RAM, in December 2026. They were not measured under identical conditions:

- **Before:** one reading of each original on the last day it was in use, because they were replaced one by one. Explorer and the touch keyboard were read half an hour after starting the computer, with no folders open. CAM and Windows Search were read after 13 hours of use.
- **After:** the replacements together, 35 readings in three minutes, three hours after starting the computer. The tables show the middle value. In parentheses, the lowest and the highest when they differ by more than a couple of MB.

The readings are in [measurements](../measurements/). That computer had plenty of free memory, so do not expect one like it to feel faster.

## What the tools have in common

- **They wait to be told.** Windows can notify a program when a window opens, a file changes or the volume moves. Asking for those notifications costs almost nothing; checking over and over does not.
- **Heavy work happens in another process that ends.** Opening a menu or converting an image loads large libraries, which then stay loaded. Taskbar and Flowrate run a second copy of themselves for those tasks, and all that memory goes away when it closes.
- **They use what Windows already has.** Taskbar, Calculator and Flowrate are single C++ programs of 200 to 500 KB that draw their own windows, with no browser or framework inside.

## NZXT CAM → Flowrate

**The problem.** CAM is built on Electron, so it carries a web browser with it. It kept seven processes open and used about 7% of a processor core all the time, to control one pump and show some temperatures.

**What changed**

- With the window closed, nothing is drawn, and only the readings something depends on are taken. If nothing does, the program sleeps.
- The Kraken can follow a liquid temperature curve by itself, so Flowrate sends the curve once instead of adjusting the pump constantly.
- Reading the processor's temperature needs administrator rights. A separate 1.2 MB service does only that, and closes after a minute without requests.

With the window closed, it used no measurable processor time in 20 seconds.

**A mistake along the way.** The first version took about 75 ms to draw each frame, because it calculated the smooth edge of every rounded box pixel by pixel. Only the corners need that. Limiting it to them cut processor use with the window open from 7.6% of a core to 0.6%.

## Windows Search → QuickSearch

**The problem.** The search window reserved 234 MB all day, even when nobody was searching. Windows suspends it when it is not in use and takes its RAM back, so most of the time that cost is in reserved memory and not in RAM.

**What changed.** QuickSearch reads the list of files that NTFS already keeps on each drive, instead of going through the folders. The hard part was keeping 4.4 million names in memory:

| Version | Memory |
| --- | --- |
| Plain text, with the size and date of each file | 352 MB, the index alone |
| One byte per letter; sizes and dates are read only for the results shown | 126 MB, the whole engine |
| Names compressed in blocks, and expanded only while searching | 49 MB, the whole engine |

Compression works well because names repeat: on one of the drives, only 29% were different from each other.

**What it cost.** Searching the largest drive went from about 6 ms to 24 ms. Searching all four takes 40 to 70 ms, which still feels instant.

**Three things that were easy to miss**

- After a search, .NET held on to the work buffers, and a 38 MB process grew to as much as 148 MB. Each search now uses its own buffers and lets go of them.
- Installing a replacement saves nothing while the original keeps running. The saving came only after blocking Windows Search with [windows-search.ps1](../search/windows-search.ps1).
- The service did not stay small. It dropped to 4 MB of RAM after a search, but within half a minute it was back above 40, even if nobody searched. The next section explains why.

### Keeping the index out of RAM

Files change all the time on a computer that is on, so the service is never completely idle. Three things brought the whole index back into RAM:

| What happened | What was changed |
| --- | --- |
| Every 30 seconds it cleaned up its memory, and .NET goes through everything it manages to do that, including the index | The index is outside .NET's memory. After each cleanup, the service also lets Windows take its RAM back |
| Each file that changed rebuilt a block of about 4,000 names, creating a temporary text for every one | Names that do not change are copied as they are |
| For each change it climbed through every folder up to the root of the drive | It only checks the folder that contains the file, which already knows whether it is inside an internal one |

Both versions were given the same 4.7 million names and the same 3,000 changes. The average went from 106 to 25 MB in RAM, with half the processor time, and the two indexes ended up identical. In normal use, measured on the same day before and after installing the change, it went from 53 to 12 MB. Searching takes the same time as before.

The reserved memory hardly changed: the index is still there, and comes back into RAM when you search. It is the same thing Windows does with its own search.

## Explorer → Taskbar

**The problem.** The taskbar is not a separate program. It lives inside Explorer, together with the desktop and the folder windows. Explorer took up 84 MB of RAM half an hour after starting the computer, and between 160 and 211 MB after 13 hours of use.

Drawing another bar on top would have made things worse, because Explorer would still be there. The memory only comes back if Explorer stops being the desktop.

**What changed.** Taskbar takes Explorer's place at sign-in. The bar itself uses about 4 MB of RAM. The desktop icons are still Windows' own icon view, in a process of 6 to 7 MB. The rest is the guardian and two small parts of Windows that used to run inside Explorer. Explorer now loads only when you open a folder, and takes up another 8 MB with one open.

**What broke.** Explorer does many things that nobody notices until it is gone:

| What happened | Why | What fixed it |
| --- | --- | --- |
| Black desktop with no icons | Explorer draws both | A separate process draws them |
| Open programs missing from the bar | Windows only reports windows to the program registered as the task window | Taskbar registers itself, with an undocumented function |
| New folders did not show up until pressing F5 | Explorer sets up the server that announces file changes | Taskbar creates that server and shares it |
| Settings and Store apps failed with "Class not registered" | They need a component that Explorer starts and that only Microsoft programs may host | Taskbar starts Microsoft's own host when one of those apps opens |
| Store apps started, but their windows never appeared | Taskbar took the desktop role back from that host, or opened the app before the host was ready | The host keeps the role while it runs, and Taskbar waits for it before opening the app |
| The first Store app opened every startup program, even the disabled ones | The host does that unless a mark says they have already been opened | Taskbar leaves that mark at sign-in |
| Win+L got stuck on the lock screen | The lock screen is a Store app too | An optional script that skips it, not yet confirmed in daily use |

The host for Store apps takes up 100 MB at first and about 32 MB later. Left running, it would use up a good part of the saving, so it stops about four seconds after the last of those apps closes.

## Calculator and touch keyboard

**Calculator.** The Windows one reserves about 70 MB for each open window. The replacement reserves 2.3 MB. It has no programmer mode, graphs, date calculations or unit conversion. Its results were compared with Python's in 37,500 operations, and no errors were found.

**Touch keyboard.** Windows loads it even on a computer without a touch screen. There was nothing to rewrite: [touch-keyboard.ps1](../taskbar/touch-keyboard.ps1) stops it from starting. The cost is losing the emoji panel (Win+period) and clipboard history (Win+V).

## What was not worth replacing

- **Snipping Tool.** It does not stay open, and the classic version uses 4 MB while it is.
- **Windows services.** All 78 service processes together added up to 262 MB, and most used between 1 and 5 MB. Turning off the ones you do not need gains more than rewriting any of them.
- **Drivers.** Windows requires Microsoft to sign them, and a mistake in one can crash the whole system.
- **Microsoft Defender.** It uses more than anything replaced here except CAM, but it is the antivirus.

## Measure it yourself

[measure.ps1](../measurements/measure.ps1) produces the figures on this page. It counts the original and its replacement in the same way, so run it before and after installing a tool:

```powershell
.\measurements\measure.ps1 -Save before
.\measurements\measure.ps1 -Save after
.\measurements\measure.ps1 -Compare
```

Each `-Save` takes readings for three minutes and keeps the middle value, the lowest and the highest. The first one replaces the `before.json` of this repository with yours. `chart.ps1`, in the same folder, draws the chart again from both files.

Compare like with like: the same time since you turned the computer on, the windows of the tools closed, and no folders open. Without `-Save`, the script shows a single reading and saves nothing.
