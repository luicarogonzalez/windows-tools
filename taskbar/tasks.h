// The programs the bar shows: the pinned ones and the ones with open windows.
#pragma once
#include "image.h"
#include "identity.h"

struct App
{
    Identity identity;
    std::wstring launch; // what to open for a new window: a shortcut, an executable or a Store app
    std::wstring name;   // empty if the executable has to be asked
    bool pinned = false;
    Image icon;
    int iconVersion = 0;       // changes with the icon and is never repeated between programs
    HICON seenIcon = nullptr;  // the last one its window reported, only to know whether it changed
    std::vector<HWND> windows; // in the order they were opened
};

/// What a program reports for the button of one of its windows.
struct WindowReport
{
    HWND window;
    Image badge; // a small image over the icon, such as the number of unread messages
    int badgeVersion = 0;
    int progressState = 0; // TBPF_*; 0 if there is no progress to show
    int progress = 0;      // from 0 to 65535
};

class TaskList
{
public:
    /// Loads the pinned programs and the windows that are already open.
    void load(int iconSize);
    const std::vector<App>& apps() const { return apps_; }
    /// The program a window belongs to, or null if it is not on the bar.
    const App* appOf(HWND window) const;

    /// Adds or removes the window depending on where it belongs now. Returns whether anything changed.
    bool update(HWND window);
    bool remove(HWND window);

    HWND active() const { return active_; }
    void setActive(HWND window);
    void setFlashing(HWND window);
    bool isFlashing(const App& app) const;

    void setBadge(HWND window, Image badge); // empty to remove it
    void setProgress(HWND window, int value);
    void setProgressState(HWND window, int state);
    /// The latest from its windows, or null if none has any.
    const WindowReport* badgeOf(const App& app) const;
    const WindowReport* progressOf(const App& app) const;

    /// Whether the program's icon depends on its window's. Not so for pinned programs or Store apps.
    bool usesWindowIcon(HWND window) const;
    /// The window reported its icon. Returns whether what has to be shown changed.
    bool offerIcon(HWND window, HICON icon);

    void setPinned(size_t index, bool pinned);
    void move(size_t from, size_t to);
    void savePins() const;

private:
    App* find(HWND window) { return const_cast<App*>(appOf(window)); }
    void setIcon(App& app, Image icon);
    WindowReport* report(HWND window);

    std::vector<App> apps_;
    std::vector<HWND> flashing_;
    std::vector<WindowReport> reports_;
    HWND active_ = nullptr;
    int iconSize_ = 24, nextIconVersion_ = 0;
};

std::wstring displayName(const App& app);

/// The window that follows the active one, going back to the first after the last. Null if the active one is not among them.
HWND windowAfter(HWND active, const std::vector<HWND>& windows);

/// The Windows taskbar's pinned programs, in order, from what it keeps in the registry.
std::vector<std::wstring> parseTaskband(const std::vector<BYTE>& favorites);
