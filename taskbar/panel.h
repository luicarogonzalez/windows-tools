// The base of the panels opened from the bar: hidden icons, volume and calendar. They sit above their button,
// take the focus and close by themselves when another window comes to the front or with Escape.
#pragma once
#include "image.h"

class Panel
{
public:
    virtual ~Panel() = default;
    bool create(HINSTANCE instance, const wchar_t* title);
    /// Opens it, or closes it if it was already open. anchor is the button, in screen coordinates.
    void toggle(const RECT& anchor, int dpi, COLORREF background);
    void hide();
    /// Hides it if it is on that monitor.
    void hideOn(HMONITOR monitor);
    bool isVisible() const { return visible_; }

protected:
    /// The size it needs right now. Empty if it has nothing to show.
    virtual SIZE measure() = 0;
    virtual void paint(Canvas& canvas) = 0;
    virtual LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    virtual void closed() {}

    int scale(int value) const { return MulDiv(value, dpi_, 96); }
    COLORREF background() const { return background_; }
    HWND window() const { return window_; }
    /// Measures and draws again.
    void update();
    void redraw() { InvalidateRect(window_, nullptr, FALSE); }
    /// Asks to be told when the mouse leaves.
    void trackLeave();

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

    static inline HWND previous_ = nullptr; // who had the focus before the panels; shared, because one can be opened from another
    HWND window_ = nullptr;
    bool visible_ = false;
    int dpi_ = 96;
    RECT anchor_{};
    COLORREF background_ = 0;
};
