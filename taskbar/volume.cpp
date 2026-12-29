#include "shell.h"

#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>
#include <wrl/implements.h>

#include <algorithm>

using Microsoft::WRL::ComPtr;

namespace
{
enum Change : WPARAM { LevelChanged, DeviceChanged };

// Windows does not document how to choose the default output: this is what its own sound panel uses.
struct __declspec(uuid("f8679f50-850a-41cf-9c72-430f290290c8")) IPolicyConfig : IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat() = 0; // of these, only the slot they take up matters
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat() = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(const wchar_t* id, ERole role) = 0;
};
constexpr CLSID PolicyConfig = {0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};

std::wstring idOf(IMMDevice& device)
{
    PWSTR text = nullptr;
    const std::wstring id = SUCCEEDED(device.GetId(&text)) ? text : L"";
    CoTaskMemFree(text);
    return id;
}

std::wstring nameOf(IMMDevice& device)
{
    std::wstring result;
    ComPtr<IPropertyStore> properties;
    PROPVARIANT name;
    if (SUCCEEDED(device.OpenPropertyStore(STGM_READ, &properties)) && SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &name)))
    {
        if (name.vt == VT_LPWSTR)
            result = name.pwszVal;
        PropVariantClear(&name);
    }
    return result;
}

template <typename Interface>
using Listener = Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, Interface>;

// Windows calls these two from other threads, so they only leave a message.
class VolumeListener : public Listener<IAudioEndpointVolumeCallback>
{
public:
    explicit VolumeListener(HWND notified) : notified_(notified) {}
    STDMETHODIMP OnNotify(AUDIO_VOLUME_NOTIFICATION_DATA*) override
    {
        PostMessageW(notified_, volumeMessage, LevelChanged, 0);
        return S_OK;
    }

private:
    HWND notified_;
};

class DeviceListener : public Listener<IMMNotificationClient>
{
public:
    explicit DeviceListener(HWND notified) : notified_(notified) {}
    STDMETHODIMP OnDefaultDeviceChanged(EDataFlow flow, ERole role, const wchar_t*) override
    {
        if (flow == eRender && role == eConsole)
            PostMessageW(notified_, volumeMessage, DeviceChanged, 0);
        return S_OK;
    }
    STDMETHODIMP OnDeviceStateChanged(const wchar_t*, DWORD) override
    {
        PostMessageW(notified_, volumeMessage, DeviceChanged, 0);
        return S_OK;
    }
    STDMETHODIMP OnDeviceAdded(const wchar_t*) override { return S_OK; }
    STDMETHODIMP OnDeviceRemoved(const wchar_t*) override { return S_OK; }
    STDMETHODIMP OnPropertyValueChanged(const wchar_t*, const PROPERTYKEY) override { return S_OK; }

private:
    HWND notified_;
};

// Measurements at 96 DPI.
constexpr int PanelWidth = 360, PanelHeight = 98, Margin = 16, TrackTop = 62, ThumbWidth = 8, ThumbHeight = 24, MuteWidth = 40, NumberWidth = 44,
              HeaderHeight = 40, RowHeight = 40, ListGap = 8, ArrowWidth = 28;
}

Volume::~Volume()
{
    disconnect();
    if (sound_)
        CloseHandle(sound_);
}

void Volume::start(HWND notified)
{
    notified_ = notified;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices_))))
        return;
    deviceListener_ = Microsoft::WRL::Make<DeviceListener>(notified);
    devices_->RegisterEndpointNotificationCallback(deviceListener_.Get());
    reconnect();
}

void Volume::disconnect()
{
    if (endpoint_ && volumeListener_)
        endpoint_->UnregisterControlChangeNotify(volumeListener_.Get());
    endpoint_.Reset();
    volumeListener_.Reset();
}

void Volume::reconnect()
{
    disconnect();
    deviceName_.clear();
    deviceId_.clear();
    ComPtr<IMMDevice> device;
    if (!devices_ || FAILED(devices_->GetDefaultAudioEndpoint(eRender, eConsole, &device)) ||
        FAILED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, &endpoint_)))
        return;
    volumeListener_ = Microsoft::WRL::Make<VolumeListener>(notified_);
    endpoint_->RegisterControlChangeNotify(volumeListener_.Get());

    deviceName_ = nameOf(*device.Get());
    deviceId_ = idOf(*device.Get());

    // It plays through the new output, so hearing it confirms that the change worked. If it changed for another reason, such
    // as plugging in headphones, nothing plays.
    if (!chosen_.empty() && deviceId_ == chosen_)
    {
        chosen_.clear();
        playSound();
    }
}

std::vector<AudioOutput> Volume::outputs() const
{
    std::vector<AudioOutput> result;
    ComPtr<IMMDeviceCollection> all;
    UINT count = 0;
    if (devices_ && SUCCEEDED(devices_->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &all)))
        all->GetCount(&count);
    for (UINT i = 0; i < count; i++)
    {
        ComPtr<IMMDevice> device;
        if (SUCCEEDED(all->Item(i, &device)))
            result.push_back({idOf(*device.Get()), nameOf(*device.Get())});
    }
    std::sort(result.begin(), result.end(), [](const AudioOutput& a, const AudioOutput& b) { return lstrcmpiW(a.name.c_str(), b.name.c_str()) < 0; });
    return result;
}

bool Volume::choose(const std::wstring& id)
{
    chosen_ = id;
    ComPtr<IPolicyConfig> policy;
    const bool done = SUCCEEDED(CoCreateInstance(PolicyConfig, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&policy))) &&
                      SUCCEEDED(policy->SetDefaultEndpoint(id.c_str(), eConsole)) && SUCCEEDED(policy->SetDefaultEndpoint(id.c_str(), eMultimedia));
    if (!done)
        chosen_.clear();
    return done;
}

int Volume::percent() const
{
    float level = 0;
    if (endpoint_)
        endpoint_->GetMasterVolumeLevelScalar(&level);
    return static_cast<int>(level * 100 + 0.5f);
}

bool Volume::isMuted() const
{
    BOOL muted = FALSE;
    if (endpoint_)
        endpoint_->GetMute(&muted);
    return muted;
}

void Volume::setPercent(int percent)
{
    if (endpoint_)
        endpoint_->SetMasterVolumeLevelScalar(std::clamp(percent, 0, 100) / 100.0f, nullptr);
}

void Volume::setMuted(bool muted)
{
    if (endpoint_)
        endpoint_->SetMute(muted, nullptr);
}

void Volume::playSound()
{
    if (sound_)
    {
        TerminateProcess(sound_, 0);
        CloseHandle(sound_);
    }
    startHelper(L"--sound", &sound_);
}

void Volume::change(int delta)
{
    if (isMuted())
        setMuted(false);
    setPercent(percent() + delta);
}

wchar_t volumeGlyph(int percent, bool muted)
{
    return muted ? L'\uE74F' : percent == 0 ? L'\uE992' : percent < 33 ? L'\uE993' : percent < 66 ? L'\uE994' : L'\uE995';
}

SIZE VolumePanel::measure()
{
    if (outputs_.empty())
        outputs_ = shell.volume().outputs();
    return {scale(PanelWidth), listHeight() + scale(PanelHeight)};
}

void VolumePanel::closed()
{
    outputs_.clear();
    expanded_ = false;
    over_ = Nothing;
}

void VolumePanel::outputsChanged()
{
    if (!isVisible())
        return;
    outputs_.clear();
    over_ = Nothing;
    update();
}

int VolumePanel::listHeight() const { return expanded_ && canChoose() ? scale(ListGap + RowHeight * static_cast<int>(outputs_.size())) : 0; }

RECT VolumePanel::row(int index) const { return {0, scale(ListGap + RowHeight * index), scale(PanelWidth), scale(ListGap + RowHeight * (index + 1))}; }

RECT VolumePanel::header() const { return {0, listHeight(), scale(PanelWidth), listHeight() + scale(HeaderHeight)}; }

int VolumePanel::targetAt(POINT point) const
{
    const RECT mute = muteButton(), title = header();
    if (PtInRect(&mute, point))
        return Mute;
    if (!canChoose())
        return Nothing;
    if (PtInRect(&title, point))
        return Header;
    for (int i = 0; expanded_ && i < static_cast<int>(outputs_.size()); i++)
        if (const RECT area = row(i); PtInRect(&area, point))
            return i;
    return Nothing;
}

void VolumePanel::clicked(int target)
{
    Volume& volume = shell.volume();
    if (target == Mute)
        volume.setMuted(!volume.isMuted());
    else
    {
        // Choosing one collapses the list. The name and the level change when Windows reports that it has switched.
        if (target != Header && outputs_[target].id != volume.deviceId() && !volume.choose(outputs_[target].id))
            MessageBeep(MB_ICONWARNING);
        expanded_ = target == Header && !expanded_;
        over_ = Nothing;
    }
    update();
}

RECT VolumePanel::muteButton() const
{
    const int top = listHeight();
    return {scale(Margin / 2), top + scale(TrackTop - 20), scale(Margin / 2 + MuteWidth), top + scale(TrackTop + 20)};
}

RECT VolumePanel::track() const
{
    const int top = listHeight();
    return {scale(Margin + MuteWidth), top + scale(TrackTop - ThumbHeight / 2), scale(PanelWidth - Margin - NumberWidth), top + scale(TrackTop + ThumbHeight / 2)};
}

void VolumePanel::setFromMouse(int x)
{
    const RECT area = track();
    shell.volume().setPercent(MulDiv(x - area.left, 100, area.right - area.left));
    redraw();
}

LRESULT VolumePanel::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    RECT slider = track();
    InflateRect(&slider, scale(ThumbWidth), scale(8)); // easier to hit
    Volume& volume = shell.volume();
    switch (message)
    {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        if (const int target = targetAt(point); target != Nothing)
            clicked(target);
        else if (PtInRect(&slider, point))
        {
            dragging_ = true;
            SetCapture(window());
            setFromMouse(point.x);
        }
        return 0;

    case WM_MOUSEMOVE:
        if (dragging_)
            setFromMouse(point.x);
        trackLeave();
        if (const int over = dragging_ ? Nothing : targetAt(point); over != over_)
        {
            over_ = over;
            redraw();
        }
        return 0;

    case WM_MOUSELEAVE:
        over_ = Nothing;
        redraw();
        return 0;

    case WM_LBUTTONUP:
        if (dragging_)
            volume.playSound(); // like the Windows panel: letting go plays the new level
        ReleaseCapture();
        return 0;

    case WM_CAPTURECHANGED:
        dragging_ = false;
        return 0;

    case WM_MOUSEWHEEL:
        volume.change(GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? 2 : -2);
        return 0;

    case WM_KEYDOWN:
        if (wParam == VK_UP || wParam == VK_RIGHT)
            volume.change(2);
        else if (wParam == VK_DOWN || wParam == VK_LEFT)
            volume.change(-2);
        return 0;
    }
    return Panel::handle(message, wParam, lParam);
}

void VolumePanel::paint(Canvas& canvas)
{
    const Volume& volume = shell.volume();
    const Theme& theme = shell.theme();
    const int percent = volume.percent();
    const bool muted = volume.isMuted();

    for (int i = 0; listHeight() > 0 && i < static_cast<int>(outputs_.size()); i++)
    {
        const RECT area = row(i);
        if (over_ == i)
            canvas.fill(area, theme.highlight, 26);
        if (outputs_[i].id == volume.deviceId())
            canvas.fill({area.left, area.top + scale(8), area.left + scale(4), area.bottom - scale(8)}, theme.accent);
        canvas.text(outputs_[i].name, {area.left + scale(Margin), area.top, area.right - scale(Margin), area.bottom}, font(scale(14)), theme.text,
                    DT_LEFT | DT_END_ELLIPSIS);
    }

    const RECT title = header();
    if (over_ == Header)
        canvas.fill(title, theme.highlight, 26);
    canvas.text(volume.isAvailable() ? volume.deviceName() : L"No audio output device is installed",
                {scale(Margin), title.top + scale(8), scale(PanelWidth - Margin - (canChoose() ? ArrowWidth : 0)), title.top + scale(36)}, font(scale(14)),
                theme.text, DT_LEFT | DT_END_ELLIPSIS);
    if (canChoose()) // the arrow points the way the list moves: up when opening it
        canvas.text(expanded_ ? L"\uE70D" : L"\uE70E", {scale(PanelWidth - Margin / 2 - ArrowWidth), title.top + scale(8), scale(PanelWidth - Margin / 2), title.top + scale(36)},
                    font(scale(12), GlyphFace), theme.text);
    const RECT mute = muteButton();
    if (over_ == Mute)
        canvas.fill(mute, theme.highlight, 26);
    canvas.text(std::wstring(1, volumeGlyph(percent, muted)), mute, font(scale(20), GlyphFace), theme.text);

    const RECT area = track();
    const int middle = (area.top + area.bottom) / 2, at = area.left + MulDiv(area.right - area.left, percent, 100);
    const COLORREF level = muted ? theme.text : theme.accent;
    canvas.fill({area.left, middle - scale(1), area.right, middle + scale(1)}, theme.text, 102);
    canvas.fill({area.left, middle - scale(1), at, middle + scale(1)}, level, muted ? 160 : 255);
    canvas.fill({at - scale(ThumbWidth / 2), area.top, at + scale(ThumbWidth / 2), area.bottom}, level);
    canvas.text(std::to_wstring(percent), {area.right, area.top - scale(6), scale(PanelWidth - Margin / 2), area.bottom + scale(6)}, font(scale(22)),
                theme.text);
}
