#include "prepare.h"
#include "common.h"
#include "kraken.h"
#include "screen.h"

#include <algorithm>

#include <objidl.h>
namespace Gdiplus // its headers use the min and max macros, which are turned off here
{
using std::max;
using std::min;
}
#include <gdiplus.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <wrl/client.h>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "windowscodecs.lib")

using Microsoft::WRL::ComPtr;

namespace
{
struct Graphics
{
    ULONG_PTR token = 0;
    Graphics()
    {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&token, &input, nullptr);
    }
    ~Graphics()
    {
        Gdiplus::GdiplusShutdown(token);
        CoUninitialize();
    }
};

/// Draws the current frame filling the square, cropping what is left over, and rotates it.
void drawCover(Gdiplus::Bitmap& target, Gdiplus::Image& source, int orientation)
{
    const float size = static_cast<float>(target.GetWidth());
    const float width = static_cast<float>(source.GetWidth()), height = static_cast<float>(source.GetHeight());
    const float zoom = size / std::min(width, height);
    Gdiplus::Graphics graphics(&target);
    graphics.Clear(Gdiplus::Color(255, 0, 0, 0));
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    graphics.TranslateTransform(size / 2, size / 2);
    graphics.RotateTransform(90.f * orientation);
    graphics.DrawImage(&source, Gdiplus::RectF(-width * zoom / 2, -height * zoom / 2, width * zoom, height * zoom), 0, 0, width, height, Gdiplus::UnitPixel);
}

std::vector<BYTE> pixelsOf(Gdiplus::Bitmap& bitmap)
{
    const int size = static_cast<int>(bitmap.GetWidth());
    std::vector<BYTE> pixels(size_t(size) * size * 4);
    Gdiplus::BitmapData data{};
    data.Width = data.Height = size;
    data.Stride = size * 4;
    data.PixelFormat = PixelFormat32bppRGB;
    data.Scan0 = pixels.data();
    const Gdiplus::Rect all(0, 0, size, size);
    if (bitmap.LockBits(&all, Gdiplus::ImageLockModeRead | Gdiplus::ImageLockModeUserInputBuf, PixelFormat32bppRGB, &data) == Gdiplus::Ok) bitmap.UnlockBits(&data);
    return pixels;
}

/// Each frame's delay, in hundredths of a second.
std::vector<USHORT> frameDelays(Gdiplus::Image& image, UINT frames)
{
    std::vector<USHORT> delays(frames, 10);
    const UINT size = image.GetPropertyItemSize(PropertyTagFrameDelay);
    if (!size) return delays;
    std::vector<BYTE> buffer(size);
    const auto item = reinterpret_cast<Gdiplus::PropertyItem*>(buffer.data());
    if (image.GetPropertyItem(PropertyTagFrameDelay, size, item) != Gdiplus::Ok) return delays;
    for (UINT i = 0; i < frames && i < item->length / sizeof(ULONG); i++)
    {
        const ULONG delay = static_cast<const ULONG*>(item->value)[i];
        delays[i] = static_cast<USHORT>(delay < 2 ? 10 : std::min<ULONG>(delay, 6000)); // browsers treat 0 and 1 as 10
    }
    return delays;
}

bool setValue(IWICMetadataQueryWriter* writer, const wchar_t* name, const PROPVARIANT& value) { return SUCCEEDED(writer->SetMetadataByName(name, &value)); }

PROPVARIANT bytesValue(std::vector<BYTE>& bytes)
{
    PROPVARIANT value{};
    value.vt = VT_UI1 | VT_VECTOR;
    value.caub = {static_cast<ULONG>(bytes.size()), bytes.data()};
    return value;
}

std::vector<BYTE> encodeGif(Gdiplus::Image& source, UINT frames, int orientation)
{
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) || FAILED(factory->CreateEncoder(GUID_ContainerFormatGif, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)))
        return {};

    // The overall size, which the pump needs, and endless looping.
    ComPtr<IWICMetadataQueryWriter> metadata;
    if (SUCCEEDED(encoder->GetMetadataQueryWriter(&metadata)))
    {
        PROPVARIANT size{};
        size.vt = VT_UI2;
        size.uiVal = ScreenSize;
        setValue(metadata.Get(), L"/logscrdesc/Width", size);
        setValue(metadata.Get(), L"/logscrdesc/Height", size);
        std::vector<BYTE> application{'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0'}, loop{3, 1, 0, 0, 0};
        setValue(metadata.Get(), L"/appext/application", bytesValue(application));
        setValue(metadata.Get(), L"/appext/data", bytesValue(loop));
    }

    const std::vector<USHORT> delays = frameDelays(source, frames);
    for (UINT i = 0; i < frames; i++)
    {
        source.SelectActiveFrame(&Gdiplus::FrameDimensionTime, i);
        Gdiplus::Bitmap canvas(ScreenSize, ScreenSize, PixelFormat32bppRGB);
        drawCover(canvas, source, orientation);
        std::vector<BYTE> pixels = pixelsOf(canvas);

        ComPtr<IWICBitmap> bitmap;
        ComPtr<IWICPalette> palette;
        ComPtr<IWICFormatConverter> indexed;
        ComPtr<IWICBitmapFrameEncode> frame;
        GUID format = GUID_WICPixelFormat8bppIndexed;
        if (FAILED(factory->CreateBitmapFromMemory(ScreenSize, ScreenSize, GUID_WICPixelFormat32bppBGR, ScreenSize * 4, static_cast<UINT>(pixels.size()),
                                                   pixels.data(), &bitmap)) ||
            FAILED(factory->CreatePalette(&palette)) || FAILED(palette->InitializeFromBitmap(bitmap.Get(), 256, FALSE)) ||
            FAILED(factory->CreateFormatConverter(&indexed)) ||
            FAILED(indexed->Initialize(bitmap.Get(), format, WICBitmapDitherTypeErrorDiffusion, palette.Get(), 0, WICBitmapPaletteTypeCustom)) ||
            (i == 0 && FAILED(encoder->SetPalette(palette.Get()))) || FAILED(encoder->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr)) || FAILED(frame->SetSize(ScreenSize, ScreenSize)) ||
            FAILED(frame->SetPixelFormat(&format)) || FAILED(frame->SetPalette(palette.Get())))
            return {};
        ComPtr<IWICMetadataQueryWriter> frameMetadata;
        if (SUCCEEDED(frame->GetMetadataQueryWriter(&frameMetadata)))
        {
            PROPVARIANT delay{};
            delay.vt = VT_UI2;
            delay.uiVal = delays[i];
            setValue(frameMetadata.Get(), L"/grctlext/Delay", delay);
        }
        if (FAILED(frame->WriteSource(indexed.Get(), nullptr)) || FAILED(frame->Commit())) return {};
    }
    if (FAILED(encoder->Commit())) return {};

    STATSTG details{};
    stream->Stat(&details, STATFLAG_NONAME);
    std::vector<BYTE> data(static_cast<size_t>(details.cbSize.QuadPart));
    ULONG read = 0;
    stream->Seek({}, STREAM_SEEK_SET, nullptr);
    stream->Read(data.data(), static_cast<ULONG>(data.size()), &read);
    return read == data.size() ? data : std::vector<BYTE>{};
}
} // namespace

int prepareImage(const std::wstring& image, int orientation)
{
    if (image.empty() || image != fileName(image)) return 1;
    const Graphics graphics;
    std::vector<BYTE> ready, thumbnail;
    {
        Gdiplus::Bitmap source((imagesFolder() + L"\\" + image).c_str());
        if (source.GetLastStatus() != Gdiplus::Ok || !source.GetWidth() || !source.GetHeight()) return 2;
        Gdiplus::Bitmap reduced(ThumbnailSize, ThumbnailSize, PixelFormat32bppRGB);
        drawCover(reduced, source, 0);
        thumbnail = pixelsOf(reduced);

        GUID format{};
        source.GetRawFormat(&format);
        const UINT frames = format == Gdiplus::ImageFormatGIF ? source.GetFrameCount(&Gdiplus::FrameDimensionTime) : 1;
        if (frames > 1) ready = encodeGif(source, frames, orientation & 3);
        else
        {
            Gdiplus::Bitmap canvas(ScreenSize, ScreenSize, PixelFormat32bppRGB);
            drawCover(canvas, source, orientation & 3);
            ready = pixelsOf(canvas);
            for (size_t i = 0; i < ready.size(); i += 4) // from blue, green, red to red, green, blue
            {
                std::swap(ready[i], ready[i + 2]);
                ready[i + 3] = 0;
            }
        }
    }
    if (ready.empty()) return 3;
    writeFile(thumbnailPath(image), thumbnail.data(), thumbnail.size());
    return writeFile(readyImagePath(image, orientation & 3), ready.data(), ready.size()) ? 0 : 4;
}

int chooseImage(HWND owner)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return 1;
    const COMDLG_FILTERSPEC types[] = {{L"Images and GIFs", L"*.gif;*.png;*.jpg;*.jpeg;*.bmp;*.tif;*.tiff"}};
    dialog->SetFileTypes(1, types);
    ComPtr<IShellItem> folder; // the first time, it opens on the images Flowrate already has
    if (SUCCEEDED(SHCreateItemFromParsingName(imagesFolder().c_str(), nullptr, IID_PPV_ARGS(&folder)))) dialog->SetDefaultFolder(folder.Get());
    dialog->SetTitle(L"Image for the pump's screen");
    ComPtr<IShellItem> item;
    wchar_t* path = nullptr;
    if (FAILED(dialog->Show(owner)) || FAILED(dialog->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) return 1;
    const std::wstring source = path, name = fileName(source);
    CoTaskMemFree(path);

    // If there is already another one with that name, a number is added, so as not to change the one another profile uses.
    std::wstring chosen = name;
    const size_t dot = name.find_last_of(L'.');
    const bool already = lower(source) == lower(imagesFolder() + L"\\" + name);
    for (int i = 2; !already && GetFileAttributesW((imagesFolder() + L"\\" + chosen).c_str()) != INVALID_FILE_ATTRIBUTES; i++)
        chosen = name.substr(0, dot) + format(L" %d", i) + (dot == std::wstring::npos ? L"" : name.substr(dot));
    if (!already && !CopyFileW(source.c_str(), (imagesFolder() + L"\\" + chosen).c_str(), TRUE)) return 1;

    COPYDATASTRUCT message{ChosenImage, static_cast<DWORD>((chosen.size() + 1) * sizeof(wchar_t)), chosen.data()};
    SendMessageTimeoutW(owner, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&message), SMTO_ABORTIFHUNG, 5000, nullptr);
    return 0;
}
