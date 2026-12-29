// One-off tasks that run in a separate process and finish right away, launched with startHelper.
#pragma once
#include "common.h"

/// Interprets the command line. Returns false if it does not ask for any of these tasks:
///   --open "target"            opens a program or file
///   --open-admin "target"      the same, as administrator
///   --desktop-menu x y         shows a menu at that point with what is on the desktop
///   --run                      the "Run" dialog
///   --power action             lock, sign-out, sleep, restart or shut-down
///   --status                   finds out the network, Bluetooth and USB drive status for the bar's icons
///   --eject x y                shows a menu at that point to eject USB drives
///   --sound                    the Windows default sound, through the chosen sound output
///   --change-server window     delivers file change notifications from that window (see change_server.h)
///   --startup                  opens the session's startup programs, if nobody has opened them yet
///   --store                    keeps Store apps working without Explorer while any of them is open
///   --desktop                  the wallpaper and the desktop icons; this one does not finish right away either
///   --backdrop                 recomputes the bar's colors from the wallpaper and, if needed, prepares the desktop's image
bool runHelper();

/// Where --backdrop leaves the colors for the monitor that starts at that point: a row of BGRX, from left to right.
std::wstring backdropValue(int left, int top);
