// Store apps (Settings, Photos, Sticky Notes...) when Explorer is not there.
//
// To open and close they need a part of Windows that Explorer normally starts, and that Windows only lets
// Microsoft programs host. ShellAppRuntime.exe is the one it ships for machines without Explorer. It takes up quite a bit
// of memory, so it only runs while one of these apps is open.
#pragma once
#include "common.h"

/// Recognizes the Windows key pressed and released on its own, with no other key in between.
class StartKey
{
public:
    enum class Event { None, Pressed, Tapped };
    Event next(DWORD key, bool isDown);

private:
    bool held_ = false, alone_ = false;
};

/// Whether a Store app opens it: it can be the app itself, a file or a URI such as ms-settings:
bool opensStoreApp(const std::wstring& target);

/// Whether it cannot be shown without the host. Others, like Claude or Spotify, are ordinary programs that are just
/// installed from the Store.
bool needsStoreHost(const std::wstring& id);

/// Opens a Store app by its identifier. Returns false if it could not.
bool openStoreApp(const std::wstring& id);

/// Starts the host if needed and waits for it to respond.
void prepareStoreApps();

/// Starts it and looks after it until the last Store app is closed. This is the helper's --store task.
void hostStoreApps();
