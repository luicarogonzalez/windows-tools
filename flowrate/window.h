// The main window. It is created when opened and destroyed when closed, so as not to take up memory while it is not in use.
#pragma once
#include "app.h"
#include "canvas.h"
#include "sensors.h"

#include <deque>

class MainWindow
{
public:
    explicit MainWindow(App& app) : app_(app) {}
    ~MainWindow();
    void show();
    bool isOpen() const { return window_ != nullptr; }
    MetricSet metrics() const;
    void onReadings(const Readings& readings);
    void onThemeChanged();
    void refresh() { if (window_) InvalidateRect(window_, nullptr, FALSE); }

private:
    enum class Page { Summary, Cooling, Lights, Screen, Profiles, Computer, Options, Count };

    /// A zone that responds to the mouse or the keyboard. They are created again on every draw.
    struct Zone
    {
        RECT area;
        std::function<void()> click;
        std::function<void(POINT)> drag;
        std::function<void(int)> step; // keyboard arrows and wheel
    };
    struct Fonts
    {
        HFONT text = nullptr, strong = nullptr, caption = nullptr, title = nullptr, value = nullptr, medium = nullptr, icons = nullptr;
    };

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK nameProc(HWND edit, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    int px(int value) const { return MulDiv(value, dpi_, 96); }
    RECT area(int left, int top, int right, int bottom) const { return {px(left), px(top), px(right), px(bottom)}; }

    void createFonts();
    void deleteFonts();
    void paint();
    void drawNavigation();
    void drawSummary(RECT page);
    void drawCooling(RECT page);
    void drawChannel(RECT panel, bool pump);
    void drawCurve(RECT plot, ChannelCooling& cooling, bool pump);
    void drawLights(RECT page);
    void drawScreenPage(RECT page);
    void drawPreview(RECT square);
    void drawProfiles(RECT page);
    void drawComputer(RECT page);
    void drawOptions(RECT page);

    // Common pieces.
    bool zone(const RECT& area, std::function<void()> click, std::function<void(POINT)> drag = {}, std::function<void(int)> step = {});
    void title(RECT& page, const std::wstring& text, const std::wstring& detail = {});
    void panel(const RECT& area);
    void button(const RECT& area, const std::wstring& text, std::function<void()> click, bool selected = false, bool enabled = true);
    void segments(RECT area, const std::vector<std::wstring>& options, int selected, std::function<void(int)> choose, bool enabled = true);
    void toggle(const RECT& area, const std::wstring& text, bool value, std::function<void(bool)> change);
    void slider(const RECT& area, const std::wstring& text, const std::wstring& shown, int value, int low, int high, std::function<void(int)> change);
    void meter(const RECT& area, double fraction);
    void history(const RECT& area, Metric metric);
    void swatch(const RECT& area, COLORREF& color);
    void metricButton(const RECT& area, const std::wstring& label, Metric& metric);
    void hero(const RECT& area, Metric metric);
    std::wstring value(Metric metric) const { return showText(metric, readings_[metric], app_.settings.fahrenheit); }

    void press(POINT point);
    void release(POINT point);
    void focusNext(int direction);
    void startRename(int profile, const RECT& area);
    void finishRename(bool accept);
    void editPrograms(int profile);

    App& app_;
    HWND window_ = nullptr, nameEdit_ = nullptr;
    int dpi_ = 96, renaming_ = -1;
    Fonts fonts_;
    Canvas canvas_, preview_;
    Page page_ = Page::Summary;
    std::vector<Zone> zones_;
    POINT mouse_{-1, -1};
    int pressed_ = -1, focus_ = -1;
    bool focusVisible_ = false;

    Readings readings_;
    std::array<std::deque<float>, MetricCount> history_;
    std::vector<DriveUse> drives_;
    ULONGLONG drivesAt_ = 0;
    std::vector<std::pair<std::wstring, std::wstring>> specs_;
    std::wstring thumbnailName_;
    std::vector<BYTE> thumbnail_;
    bool sensorDriver_ = false;
};
