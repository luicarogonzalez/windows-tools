// What the network, Bluetooth and USB icons show. The helper process finds it out, sends it to the bar and ends:
// that way the libraries needed to ask do not keep taking up memory.
#pragma once
#include "common.h"

enum class Network : DWORD { Offline, Wired, Wireless };

struct SystemStatus
{
    Network network = Network::Offline;
    BOOL hasInternet = FALSE, hasBluetooth = FALSE, hasEjectable = FALSE;
    wchar_t networkName[64] = L"";
};

/// The dwData of the WM_COPYDATA that carries a SystemStatus.
constexpr ULONG_PTR SystemStatusData = 0x42415252;

SystemStatus readSystemStatus();
void sendSystemStatus();

/// A menu to eject USB drives.
void showEjectMenu(POINT point);
