// The overall control: receives what Windows reports and decides what to do with each click. The bars (one per monitor)
// and the thumbnails only draw and report.
#pragma once
#include "notices.h"
#include "tray.h"
#include "bar.h"
#include "calendar.h"
#include "status.h"
#include "popup.h"
#include "hidden_icons.h"
#include "tasks.h"
#include "volume.h"

#include <memory>

class Shell
{
public:
    /// standalone: the bar is the session's desktop, without Explorer, and takes over what Explorer did.
    bool start(HINSTANCE instance, bool standalone);

    bool isStandalone() const { return standalone_; }
    const TaskList& tasks() const { return tasks_; }
    Tray& tray() { return tray_; }
    Volume& volume() { return volume_; }
    Notices& notices() { return notices_; }
    /// Notifications go above the primary monitor's bar: the area left free on top of it.
    void noticeCorner(RECT& area, int& dpi) const;
    const Theme& theme() const { return theme_; }
    bool showsDesktopToolbar() const { return desktopToolbar_; }
    const std::wstring& desktopName() const { return desktopName_; }

    // What the bars report.
    void hoverChanged(Bar& bar, const Slot* slot); // null if the mouse is not over any button
    void clicked(Bar& bar, const Slot& slot, bool newWindow, bool asAdministrator);
    void showMenu(Bar& bar, const Slot* slot, POINT point);
    void reorder(size_t from, size_t to);
    void reordered() { tasks_.savePins(); }
    void draggedOver(const App& app);

    // What the thumbnails report.
    void raise(HWND window);
    void close(HWND window);

    // What the tray reports.
    void trayChanged();
    RECT areaOfTrayIcon(int icon) const;
    void progressChanged(HWND window, int value);
    void progressStateChanged(HWND window, int state);
    void badgeChanged(HWND window, HICON icon);
    void buttonRequested(HWND window);
    void hiddenIconHovered(int icon, const RECT& area, int dpi); // -1 if the mouse left
    bool isOverBar(POINT point) const;
    void wheelOverTray(int icon, int delta);

private:
    static LRESULT CALLBACK controlProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static void CALLBACK cloakChanged(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD thread, DWORD time);
    static void CALLBACK foregroundChanged(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD thread, DWORD time);
    static void CALLBACK iconArrived(HWND window, UINT message, ULONG_PTR data, LRESULT icon);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void windowMessage(WPARAM code, HWND window);
    /// Windows asks where a window's button is, to animate it from there when minimizing or restoring it.
    bool answerButtonArea(SHELLHOOKINFO& question) const;

    void loadTheme();
    void createBars();
    void refresh();
    void scheduleClock();
    void settle();
    void stayOnTop();
    void updateFullscreen();
    void requestIcon(HWND window);

    void showPopup(Bar& bar, const Slot& slot);
    void showTrayTip(int icon, const RECT& area, int dpi);
    void closeTrayTip();
    void activate(HWND window);
    /// Switches to the button under the mouse, unless the mouse is only crossing it on its way to the thumbnails.
    void switchPopup();
    void hidePopup();
    void watchPopup();
    void open(const std::wstring& target, bool asAdministrator = false);
    void showAppMenu(size_t index, POINT point);
    void showBarMenu(POINT point);
    void showSystemMenu(POINT point);
    Bar* primaryBar() const;
    void reserveWorkArea();
    void updateSystemIcons();
    void updateVolumeIcon();
    void systemIconClicked(UINT id, UINT message);
    void mediaKey(int command);
    void openSearch();
    void shortcut(int id);
    void toggleDesktop();
    void minimizeAll();
    void restoreAll();
    int track(HMENU menu, POINT point);

    HINSTANCE instance_ = nullptr;
    HWND control_ = nullptr;
    UINT shellHookMessage_ = 0, explorerStartedMessage_ = 0;
    bool standalone_ = false;
    TaskList tasks_;
    Tray tray_;
    HiddenIcons hiddenIcons_;
    Volume volume_;
    VolumePanel volumePanel_;
    Calendar calendar_;
    Notices notices_;
    SystemStatus status_;
    std::vector<HWND> minimized_; // the ones "Show desktop" minimized, from front to back
    Theme theme_;
    std::wstring desktopName_;
    bool desktopToolbar_ = true;
    std::vector<std::unique_ptr<Bar>> bars_;
    Popup popup_;
    Bar* hoverBar_ = nullptr;
    Slot hoverSlot_;
    bool switching_ = false; // there are thumbnails showing and the mouse moved to another button
    POINT switchCursor_{};
    int outsideTicks_ = 0;
    /// The tray icon under the mouse, or whose text is showing.
    struct { int icon = -1, dpi = 96; RECT area{}; bool isOpen = false, isOwn = false; } trayTip_;
};

extern Shell shell;
