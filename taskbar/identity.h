// Which windows go on the bar and which program each one belongs to.
#pragma once
#include "common.h"

/// A program is recognized by the identifier it declares or, if it declares none, by its executable.
struct Identity
{
    std::wstring id, path;

    bool matches(const Identity& other) const;
    /// Store apps have identifiers like Microsoft.WindowsNotepad_8wekyb3d8bbwe!App
    bool isStoreApp() const { return id.find(L'!') != std::wstring::npos; }
};

bool belongsOnBar(HWND window);
Identity identify(HWND window);
std::wstring windowTitle(HWND window);

/// The Explorer window that acts as the taskbar, or null if it is not running.
HWND explorerBar();
