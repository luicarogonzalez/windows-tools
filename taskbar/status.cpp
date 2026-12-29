#include <winsock2.h> // before windows.h
#include <ws2ipdef.h>

#include "status.h"

#include <cfgmgr32.h>
#include <iphlpapi.h>
#include <netlistmgr.h>
#include <wrl/client.h>

#include <algorithm>

#pragma comment(lib, "cfgmgr32.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "ws2_32.lib")

using Microsoft::WRL::ComPtr;

namespace
{
constexpr GUID BluetoothRadio = {0x0850302A, 0xB344, 0x4fda, {0x9B, 0xE9, 0x90, 0x57, 0x6B, 0x8D, 0x46, 0xF0}};

std::wstring deviceText(DEVINST device, ULONG property)
{
    wchar_t text[256] = L"";
    ULONG size = sizeof text - sizeof(wchar_t);
    return CM_Get_DevNode_Registry_PropertyW(device, property, nullptr, text, &size, 0) == CR_SUCCESS ? text : L"";
}

struct Ejectable { DEVINST device; std::wstring name; };

/// Almost everything on USB reports itself as removable. Like Windows, only storage drives are offered, plus anything that
/// does not support being pulled out without warning.
std::vector<Ejectable> ejectableDevices()
{
    std::vector<Ejectable> result;
    ULONG size = 0;
    if (CM_Get_Device_ID_List_SizeW(&size, nullptr, CM_GETIDLIST_FILTER_PRESENT) != CR_SUCCESS)
        return result;
    std::vector<wchar_t> ids(size + 2);
    if (CM_Get_Device_ID_ListW(nullptr, ids.data(), size, CM_GETIDLIST_FILTER_PRESENT) != CR_SUCCESS)
        return result;
    for (wchar_t* id = ids.data(); *id; id += wcslen(id) + 1)
    {
        DEVINST device;
        ULONG capabilities = 0, length = sizeof capabilities;
        if (CM_Locate_DevNodeW(&device, id, 0) != CR_SUCCESS ||
            CM_Get_DevNode_Registry_PropertyW(device, CM_DRP_CAPABILITIES, nullptr, &capabilities, &length, 0) != CR_SUCCESS ||
            !(capabilities & CM_DEVCAP_REMOVABLE))
            continue;
        const std::wstring service = deviceText(device, CM_DRP_SERVICE);
        if (capabilities & CM_DEVCAP_SURPRISEREMOVALOK && !sameText(service, L"USBSTOR") && !sameText(service, L"UASPStor"))
            continue;

        // The USB bridge's name is generic; the name of the drive hanging from it is the one people recognize.
        DEVINST drive;
        std::wstring name = CM_Get_Child(&drive, device, 0) == CR_SUCCESS ? deviceText(drive, CM_DRP_FRIENDLYNAME) : L"";
        if (name.empty())
            name = deviceText(device, CM_DRP_FRIENDLYNAME);
        if (name.empty())
            name = deviceText(device, CM_DRP_DEVICEDESC);
        result.push_back({device, name});
    }
    return result;
}
}

SystemStatus readSystemStatus()
{
    SystemStatus status;
    NL_NETWORK_CONNECTIVITY_HINT hint{};
    GetNetworkConnectivityHint(&hint);
    status.hasInternet = hint.ConnectivityLevel == NetworkConnectivityLevelHintInternetAccess ||
                         hint.ConnectivityLevel == NetworkConnectivityLevelHintConstrainedInternetAccess;

    if (hint.ConnectivityLevel > NetworkConnectivityLevelHintNone)
    {
        // Which way out to the Internet would be used: nothing is sent to that address.
        sockaddr_in outside{};
        outside.sin_family = AF_INET;
        outside.sin_addr.s_addr = htonl(0x08080808);
        MIB_IF_ROW2 adapter{};
        DWORD index = 0;
        if (GetBestInterfaceEx(reinterpret_cast<sockaddr*>(&outside), &index) == NO_ERROR)
            adapter.InterfaceIndex = index;
        GetIfEntry2(&adapter);
        status.network = adapter.Type == IF_TYPE_IEEE80211 ? Network::Wireless : Network::Wired;

        ComPtr<INetworkListManager> manager;
        ComPtr<IEnumNetworks> networks;
        ComPtr<INetwork> network;
        BSTR name = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_NetworkListManager, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&manager))) &&
            SUCCEEDED(manager->GetNetworks(NLM_ENUM_NETWORK_CONNECTED, &networks)) && networks->Next(1, &network, nullptr) == S_OK &&
            SUCCEEDED(network->GetName(&name)))
            lstrcpynW(status.networkName, name, ARRAYSIZE(status.networkName));
        SysFreeString(name);
    }

    ULONG size = 0;
    GUID bluetooth = BluetoothRadio;
    status.hasBluetooth = CM_Get_Device_Interface_List_SizeW(&size, &bluetooth, nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) == CR_SUCCESS && size > 1;
    status.hasEjectable = !ejectableDevices().empty();
    return status;
}

void sendSystemStatus()
{
    SystemStatus status = readSystemStatus();
    COPYDATASTRUCT data{SystemStatusData, sizeof status, &status};
    if (HWND control = FindWindowW(ControlClass, nullptr))
        SendMessageTimeoutW(control, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data), SMTO_ABORTIFHUNG, 2000, nullptr);
}

void showEjectMenu(POINT point)
{
    const std::vector<Ejectable> devices = ejectableDevices();
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < devices.size(); i++)
        AppendMenuW(menu, MF_STRING, i + 1, (L"Eject " + devices[i].name).c_str());
    if (devices.empty())
        AppendMenuW(menu, MF_GRAYED, 0, L"No USB drives connected");
    HWND owner = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, nullptr, nullptr);
    SetForegroundWindow(owner);
    const int chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_BOTTOMALIGN | TPM_CENTERALIGN, point.x, point.y, owner, nullptr);
    DestroyMenu(menu);
    if (chosen)
    {
        PNP_VETO_TYPE veto = PNP_VetoTypeUnknown;
        wchar_t blocker[MAX_PATH] = L"";
        const std::wstring& name = devices[chosen - 1].name;
        const bool done = CM_Request_Device_EjectW(devices[chosen - 1].device, &veto, blocker, ARRAYSIZE(blocker), 0) == CR_SUCCESS && veto == PNP_VetoTypeUnknown;
        MessageBoxW(owner, (done ? L"You can now remove " + name + L"." : name + L" is in use. Close any programs that may be using it and try again.").c_str(),
                    L"Eject", MB_SETFOREGROUND | (done ? MB_ICONINFORMATION : MB_ICONWARNING));
    }
    DestroyWindow(owner);
}
