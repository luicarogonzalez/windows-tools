// The volume of the sound output, and the panel to change it.
#pragma once
#include "panel.h"

#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

/// Reports changes to the window with the volumeMessage message: there is never a need to poll.
constexpr UINT volumeMessage = WM_APP + 2;

/// A connected sound output.
struct AudioOutput
{
    std::wstring id, name;
};

class Volume
{
public:
    ~Volume();
    void start(HWND notified);
    /// A sound output was connected, or another one was chosen.
    void reconnect();

    bool isAvailable() const { return endpoint_ != nullptr; }
    int percent() const;
    bool isMuted() const;
    const std::wstring& deviceName() const { return deviceName_; }
    const std::wstring& deviceId() const { return deviceId_; }

    std::vector<AudioOutput> outputs() const;
    /// Moves the sound to that output, and plays a sound on it once it has switched. Calls stay on theirs: Windows keeps it
    /// separately.
    bool choose(const std::wstring& id);

    void setPercent(int percent);
    void setMuted(bool muted);
    /// A sound through the chosen output, to hear that it works and how loud it is. If the previous one is still playing, it
    /// is cut off.
    void playSound();
    /// Like the volume keys: it also unmutes.
    void change(int delta);

private:
    void disconnect();

    HWND notified_ = nullptr;
    std::wstring deviceName_, deviceId_;
    std::wstring chosen_; // the one picked here, until Windows reports that it has switched to it
    HANDLE sound_ = nullptr; // the process playing the last sound, even if it has already ended
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> devices_;
    Microsoft::WRL::ComPtr<IMMNotificationClient> deviceListener_;
    Microsoft::WRL::ComPtr<IAudioEndpointVolume> endpoint_;
    Microsoft::WRL::ComPtr<IAudioEndpointVolumeCallback> volumeListener_;
};

wchar_t volumeGlyph(int percent, bool muted);

class VolumePanel : public Panel
{
public:
    void refresh() { if (isVisible()) redraw(); }
    /// An output was connected, disconnected or chosen.
    void outputsChanged();

private:
    /// What can be under the mouse; from zero up, an output in the list.
    enum Target : int { Header = -3, Mute, Nothing };

    SIZE measure() override;
    void paint(Canvas& canvas) override;
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam) override;
    void closed() override;

    bool canChoose() const { return outputs_.size() > 1; }
    /// How far everything else moves down when the list is expanded.
    int listHeight() const;
    RECT row(int index) const;
    RECT header() const;
    int targetAt(POINT point) const;
    void clicked(int target);
    RECT track() const;
    RECT muteButton() const;
    void setFromMouse(int x);

    std::vector<AudioOutput> outputs_; // only while it is open
    bool dragging_ = false, expanded_ = false;
    int over_ = Nothing;
};
