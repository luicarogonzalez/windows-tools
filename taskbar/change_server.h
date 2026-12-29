// File change notifications: they are how an open folder shows what has just been created or deleted.
//
// They are delivered by a server that Explorer normally sets up. With the bar in its place nobody does, and since there is
// a desktop window, programs do not create one of their own either: a new folder does not show up until F5 is pressed.
#pragma once
#include "common.h"

/// Creates the server on a separate thread of this process. It only works while there is no desktop window, that is,
/// before SetTaskmanWindow. Returns null if it could not.
HWND createChangeServer(HWND owner);

/// Whether it is the one the programs in this session use.
bool isChangeServerPublished(HWND server);

/// Publishes it for the whole session and ends the process. This is the helper's --change-server task.
[[noreturn]] void publishChangeServer(HWND server);

/// Waits a moment for the bar to publish its own. Whoever asks for notifications before that never gets them.
void waitForChangeServer();
