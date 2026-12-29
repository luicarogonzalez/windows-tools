// What appears over a button when the mouse rests on it: thumbnails of its windows, or a text.
#pragma once
#include "image.h"

#include <dwmapi.h>

class Popup
{
public:
    bool create(HINSTANCE instance);

    /// anchor is the button, in screen coordinates.
    void showWindows(const RECT& anchor, int dpi, COLORREF background, const Image& icon, const std::vector<HWND>& windows);
    void showLabel(const RECT& anchor, int dpi, const std::wstring& text);
    void hide();

    bool isVisible() const { return visible_; }
    const std::wstring& label() const { return label_; }
    bool showsWindows() const { return visible_ && !items_.empty(); }
    /// Whether it is what belongs to that button.
    bool isFor(const RECT& anchor) const { return visible_ && EqualRect(&anchor_, &anchor); }
    /// Whether the mouse is over the thumbnails or their button, or one is being clicked.
    bool holds(POINT cursor) const;
    /// The window was closed.
    void forget(HWND window);
    /// A window changed its title.
    void titleChanged(HWND window);
    /// The active window, which is shown highlighted, changed.
    void refresh() { InvalidateRect(window_, nullptr, FALSE); }

private:
    struct Item
    {
        HWND window;
        RECT area, close, preview;
        HTHUMBNAIL thumbnail;
    };

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);

    int scale(int value) const { return MulDiv(value, dpi_, 96); }
    void setDpi(int dpi);
    void place(int width, int height, int gap);
    void layOut(const std::vector<HWND>& windows);
    void clear();
    void connectThumbnail(Item& item);
    int itemAt(POINT point) const;
    void setHover(int item, bool onClose);
    void paint(HDC target, const RECT& dirty);

    HWND window_ = nullptr;
    int dpi_ = 0;
    HFONT textFont_ = nullptr, iconFont_ = nullptr;
    bool visible_ = false, asList_ = false;
    RECT anchor_{};
    COLORREF background_ = 0;
    Image icon_;
    std::wstring label_;
    std::vector<Item> items_;
    HWND pressed_ = nullptr; // the window of the thumbnail on which the mouse button was pressed
    int hover_ = -1;
    bool onClose_ = false;
};
