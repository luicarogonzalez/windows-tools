// Mini mode: a floating strip with the chosen metrics.
#pragma once
#include "app.h"
#include "canvas.h"

class MiniWindow
{
public:
    explicit MiniWindow(App& app) : app_(app) {}
    ~MiniWindow() { hide(); }
    void show();
    void hide();
    bool isOpen() const { return window_ != nullptr; }
    /// Recomputes size, opacity and position after a settings change.
    void update();
    void onReadings(const Readings& readings);

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    int px(int value) const { return MulDiv(value, dpi_, 96); }
    void paint();

    App& app_;
    HWND window_ = nullptr;
    int dpi_ = 96;
    Canvas canvas_;
    Readings readings_;
};
