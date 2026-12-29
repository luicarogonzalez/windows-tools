// One monitor's bar: what goes where, how it is drawn and what is under the mouse.
#pragma once
#include "image.h"

#include <wrl/client.h>
#include <oleidl.h>

struct Theme
{
    bool dark = true;
    COLORREF text = RGB(255, 255, 255), highlight = RGB(255, 255, 255), accent = RGB(118, 185, 237);
};

enum class Part { None, Start, App, DesktopToolbar, TrayOverflow, TrayIcon, Clock, ActionCenter, ShowDesktop };

/// A button on the bar, with everything that defines how it looks: if two are equal there is no need to redraw.
struct Slot
{
    Part part = Part::None;
    int left = 0, right = 0;
    int index = -1; // in the list of programs or in the list of tray icons
    int iconVersion = 0, windows = 0, badgeVersion = 0;
    int progressState = 0, progress = 0; // in pixels
    bool active = false, flashing = false, hovered = false, pressed = false;
    std::wstring text;
    bool operator==(const Slot&) const = default;
};

class Bar
{
public:
    bool create(HINSTANCE instance, HMONITOR monitor);
    ~Bar();

    HMONITOR monitor() const { return monitor_; }
    int dpi() const { return dpi_; }
    bool isPrimary() const { return isPrimary_; }
    RECT area() const;
    /// Where a button is, in screen coordinates.
    RECT areaOf(const Slot& slot) const;
    /// Where a tray icon can be seen; if it is hidden, where the arrow is. Empty if this bar does not show them.
    RECT areaOfTrayIcon(int icon) const;
    /// The button of a program, by its place in the list. The whole bar if it does not have one.
    RECT areaOfApp(int index) const;
    /// The bar's color at that point.
    COLORREF colorAt(int x) const;

    void refresh();
    void loadBackdrop();
    void setFullscreen(bool fullscreen);
    void bringToTop();

    void dragOver(POINT screenPoint);
    void dragLeave();

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);

    int scale(int value) const { return MulDiv(value, dpi_, 96); }
    std::vector<Slot> layOut() const;
    int slotAt(int x) const;
    void setHover(int slot);
    void mouseMoved(int x);
    void reorderTo(int x);
    void mouseReleased(POINT point, WPARAM keys);
    /// If it is a tray icon, passes the message to its program and returns true.
    bool sendToTray(UINT message, POINT point);

    void paint(HDC target, const RECT& dirty);
    void paintApp(Canvas& canvas, const Slot& slot);
    void paintButton(Canvas& canvas, const Slot& slot, int right);
    void paintProgress(Canvas& canvas, const Slot& slot, int right);
    void paintMoreArrows(Canvas& canvas, int x, int y);

    HWND window_ = nullptr;
    HMONITOR monitor_ = nullptr;
    int dpi_ = 96, width_ = 0, height_ = 0;
    bool isPrimary_ = false, fullscreen_ = false;
    HFONT textFont_ = nullptr, iconFont_ = nullptr, smallIconFont_ = nullptr;
    std::vector<uint32_t> backdrop_;
    std::vector<Slot> slots_;
    int hover_ = -1, pressed_ = -1, pressedX_ = 0;
    bool dragging_ = false;
    Microsoft::WRL::ComPtr<IDropTarget> dropTarget_;
};
