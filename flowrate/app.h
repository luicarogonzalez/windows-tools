// The resident program: icon next to the clock, hotkey, profiles by program and owner of the windows.
#pragma once
#include "settings.h"
#include "engine.h"
#include "theme.h"

#include <functional>

class MainWindow;
class MiniWindow;

class App
{
public:
    App();
    ~App();
    int run(HINSTANCE instance, bool hidden);

    Settings settings;
    Engine engine;
    Theme theme = currentTheme();

    /// The profile in use: the chosen one, or the one for the program that is open.
    int currentProfile() const { return programProfile_ >= 0 ? programProfile_ : settings.active; }
    Profile& profile() { return settings.profiles[currentProfile()]; }
    bool byProgram() const { return programProfile_ >= 0; }
    void selectProfile(int index);
    void removeProfile(int index);

    /// Applies what changed and saves it shortly after, only once even while a control is being dragged.
    void changed();
    void updateWatch();
    void showMini(bool visible);
    HWND window() const { return window_; }
    HINSTANCE instance() const { return instance_; }

    static bool startsWithWindows();
    static void startWithWindows(bool enabled);

    /// Shows a menu and returns the chosen option, or -1. An empty text is a separator.
    int menu(HWND owner, POINT at, const std::vector<std::wstring>& items, const std::function<bool(int)>& checked = {});

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void addTrayIcon();
    void notify(const std::wstring& title, const std::wstring& text);
    void trayMenu();
    void updateHotkey();
    void updateProgramWatch();
    void checkForeground(HWND window);
    void leaveProgram();
    void applyPlan();

    HINSTANCE instance_ = nullptr;
    HWND window_ = nullptr;
    std::unique_ptr<MainWindow> main_;
    std::unique_ptr<MiniWindow> mini_;
    UINT taskbarCreated_ = 0;
    HWINEVENTHOOK foregroundHook_ = nullptr;
    HDEVNOTIFY deviceNotice_ = nullptr;
    int programProfile_ = -1;
    Handle program_; // the process that activated the profile
    bool hotkeyOn_ = false;
};
