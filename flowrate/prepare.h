// Heavy, occasional tasks that run in a separate process (see startHelper).
#pragma once
#include <string>

#include "common.h"

/// Converts an image or GIF from the images folder to the screen's format: 320 × 320, rotated, and creates its
/// thumbnail. Returns 0 if it went well.
int prepareImage(const std::wstring& image, int orientation);

/// Shows the dialog to choose an image, copies it to Flowrate's folder and sends its name to the window with
/// WM_COPYDATA.
int chooseImage(HWND owner);
constexpr ULONG_PTR ChosenImage = 0x43415544;
