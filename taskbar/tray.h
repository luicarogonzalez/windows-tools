// The icons programs put next to the clock, and what they report for their button: overlays and progress.
#pragma once
#include "image.h"

struct TrayIcon
{
    HWND owner = nullptr;
    UINT id = 0, callback = 0, version = 0;
    GUID guid{};
    bool hidden = false;   // the program asked for it
    bool showsTip = true;  // if not, the program shows its own tooltip on hover
    bool promoted = false; // goes on the bar; if not, behind the overflow arrow
    std::wstring tip, path;
    Image icon;
    int iconVersion = 0; // changes with the icon and is never repeated

    /// What identifies it between sessions, to remember whether it goes on the bar.
    std::wstring key() const { return path + L"|" + std::to_wstring(id); }
};

/// Programs look for a window of class Shell_TrayWnd and send it their icons. This class creates one in front of
/// Explorer's; while Explorer is running everything is forwarded to it, so both taskbars stay up to date.
class Tray
{
public:
    bool create(HINSTANCE instance, int iconSize);
    void destroy();

    const std::vector<TrayIcon>& icons() const { return icons_; }
    /// The ones to show on the bar, or the ones behind the overflow arrow.
    std::vector<int> shown(bool promoted) const;

    /// Makes sure it is ahead of Explorer's. If it had lost its place, it catches up with Explorer's icons.
    void stayFirst();
    /// Other programs ask this window where the taskbar is.
    void moveTo(const RECT& bar);
    /// Copies the icons Explorer already has.
    void syncWithExplorer();
    /// Removes those of programs that ended without saying so.
    void dropDead();

    /// Tells the program what the mouse did on its icon.
    void sendMouse(int index, UINT message, POINT point) const;
    void setPromoted(int index, bool promoted);
    /// Tells the program what happened to its notification. Does nothing if it already removed the icon.
    void sendNoticeEvent(HWND owner, UINT id, UINT event) const;

    /// The bar's own icons (volume, network…): they behave like the rest and their clicks go to control.
    void setOwn(HWND control, UINT callback, UINT id, const std::wstring& tip, Image icon);
    void removeOwn(HWND control, UINT id);

private:
    struct AppBarRequest;
    struct NotifyData;
    struct NotifyMessage;
    struct AreaRequest;

    static LRESULT CALLBACK trayProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK taskbandProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handleData(HWND window, WPARAM wParam, const COPYDATASTRUCT& data);
    bool apply(const NotifyMessage& message, bool accepted);
    void sendEvent(const TrayIcon& icon, UINT event, POINT point) const;
    void showNotice(const TrayIcon& icon, const NotifyData& data) const;
    LRESULT appBarReply(const AppBarRequest& request) const;
    LRESULT areaReply(const AreaRequest& request) const;
    int find(HWND owner, UINT id, const GUID& guid) const;
    void setIcon(TrayIcon& icon, Image image);
    void loadPromoted();

    HWND window_ = nullptr, taskband_ = nullptr;
    int iconSize_ = 16, nextIconVersion_ = 0;
    std::vector<TrayIcon> icons_;
    std::vector<std::wstring> promoted_;
    bool promotedSaved_ = false; // if not, the choice Windows has is copied at the start
};
