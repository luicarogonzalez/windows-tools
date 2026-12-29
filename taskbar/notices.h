// The notifications programs show from their icon next to the clock. While Explorer is running, it shows them.
#pragma once
#include "image.h"

#include <deque>

struct Notice
{
    HWND owner = nullptr;
    UINT iconId = 0;
    std::wstring title, text, source;
    Image image;
};

class Notices
{
public:
    bool create(HINSTANCE instance);
    void show(Notice notice);
    /// The program removed its icon or withdrew the notice.
    void withdraw(HWND owner, UINT iconId);
    bool isVisible() const { return !queue_.empty(); }

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);

    int scale(int value) const { return MulDiv(value, dpi_, 96); }
    void present();
    /// Closes the one on screen, tells the program how it ended and moves on to the next.
    void finish(UINT event);
    RECT closeButton() const;
    void paint(Canvas& canvas) const;

    HWND window_ = nullptr;
    int dpi_ = 96, width_ = 0, height_ = 0;
    std::deque<Notice> queue_; // the first is the one on screen
    bool hovered_ = false, overClose_ = false;
};
