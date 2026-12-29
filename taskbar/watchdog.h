// What the guardian (guardian.cpp) decides and does. It is separate so it can be tested without touching anyone's session.
#pragma once
#include "common.h"

/// Counts the bar's crashes to know when it is no longer worth opening it again.
class Patience
{
public:
    /// Records a crash. Returns true if there have already been too many in a row.
    bool runsOut(ULONGLONG now);

private:
    static constexpr size_t MaxFailures = 3;
    static constexpr ULONGLONG Period = 60'000;
    std::vector<ULONGLONG> failures_;
};

struct GuardianPlaces
{
    std::wstring bar, explorer;
    std::wstring shellKey; // within HKEY_CURRENT_USER: where Windows looks for what to open at sign-in
    std::wstring log;
};

/// The Windows program that makes Store apps work without Explorer (see store.h).
constexpr wchar_t StoreHost[] = L"ShellAppRuntime.exe";
/// The one running in this session, or null.
HANDLE openStoreHost();
/// Stops it. While it is running, Explorer cannot bring its desktop back.
void closeStoreHost();

/// Replaces Explorer: opens the bar, opens it again if it crashes and, if there is no way, leaves Explorer in its place.
class Guardian
{
public:
    explicit Guardian(GuardianPlaces places) : places_(std::move(places)) {}

    /// Makes this program what Windows opens at sign-in, for this user only.
    bool activate() const;
    /// Puts Explorer back. Does not change what is already open.
    void deactivate() const;

    enum class Ending { Asked, Failing };
    /// Returns when the bar is not going to continue: because the user asked for the Windows one or because it keeps crashing.
    Ending watch(HINSTANCE instance);
    /// Deactivates the replacement and opens Explorer. Returns false if Explorer never got to create its taskbar.
    bool returnToExplorer() const;

    /// Asks the running guardian to go back to Explorer. Returns false if there is none.
    static bool askToReturn();

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    HANDLE launch(const std::wstring& program, const wchar_t* arguments) const;
    void waitForEnd(HANDLE bar);
    void write(const std::wstring& line) const;

    GuardianPlaces places_;
    bool asked_ = false;
};
