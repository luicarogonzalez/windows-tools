#include "shell.h"
#include "helper.h"

#include <ole2.h>
#include <shobjidl.h>
#include <wrl/implements.h>

#include <algorithm>

namespace
{
constexpr wchar_t BarClass[] = L"TaskbarWindow";
constexpr UINT_PTR DragTimer = 1;
constexpr UINT DragDelay = 500;

// Measurements of the Windows 10 taskbar at 96 DPI.
constexpr int BarHeight = 40, StartWidth = 48, AppsStart = 51, AppPitch = 49, IconSize = 24, SmallIconSize = 16, LineInset = 4, LineHeight = 2;
constexpr int DesktopToolbarWidth = 90, TrayOverflowWidth = 24, TrayIconWidth = 24, ActionCenterWidth = 48, ShowDesktopWidth = 5;

constexpr wchar_t OverflowGlyph[] = L"\uE70E", ActionCenterGlyph[] = L"\uE7E7";

// How much (out of 255) each button state lightens.
constexpr int HoverTint = 26, PressedTint = 38, ActiveTint = 51, ActiveHoverTint = 77;

std::wstring clockText()
{
    wchar_t time[64] = L"", date[64] = L"";
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, nullptr, nullptr, time, ARRAYSIZE(time));
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, nullptr, nullptr, date, ARRAYSIZE(date), nullptr);
    return std::wstring(time) + L"\n" + date;
}

COLORREF progressColor(int state)
{
    return state == TBPF_ERROR ? RGB(255, 0, 0) : state == TBPF_PAUSED ? RGB(255, 240, 0) : RGB(77, 230, 57);
}

/// Dragging a file over a button brings its window to the front, so the file can be dropped there.
class DropTarget : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IDropTarget>
{
public:
    explicit DropTarget(Bar& bar) : bar_(bar) {}
    STDMETHODIMP DragEnter(IDataObject*, DWORD keys, POINTL point, DWORD* effect) override { return DragOver(keys, point, effect); }
    STDMETHODIMP DragOver(DWORD, POINTL point, DWORD* effect) override
    {
        bar_.dragOver({point.x, point.y});
        *effect = DROPEFFECT_NONE;
        return S_OK;
    }
    STDMETHODIMP DragLeave() override
    {
        bar_.dragLeave();
        return S_OK;
    }
    STDMETHODIMP Drop(IDataObject*, DWORD, POINTL, DWORD* effect) override
    {
        *effect = DROPEFFECT_NONE;
        return DragLeave();
    }

private:
    Bar& bar_;
};
}

bool Bar::create(HINSTANCE instance, HMONITOR monitor)
{
    WNDCLASSEXW type{sizeof type};
    type.style = CS_DBLCLKS;
    type.lpfnWndProc = windowProc;
    type.hInstance = instance;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = BarClass;
    RegisterClassExW(&type); // fails harmlessly if another monitor's bar already registered it

    monitor_ = monitor;
    MONITORINFO info{sizeof info};
    if (!GetMonitorInfoW(monitor, &info))
        return false;
    isPrimary_ = info.dwFlags & MONITORINFOF_PRIMARY;
    const RECT& screen = info.rcMonitor;

    // First without a size on its monitor, to find out its DPI.
    if (!CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, BarClass, L"Taskbar", WS_POPUP, screen.left, screen.bottom - 1,
                         1, 1, nullptr, nullptr, instance, this))
        return false;
    dpi_ = GetDpiForWindow(window_);
    width_ = screen.right - screen.left;
    height_ = scale(BarHeight);
    textFont_ = font(scale(12));
    iconFont_ = font(scale(16), GlyphFace);
    smallIconFont_ = font(scale(12), GlyphFace);
    loadBackdrop();
    slots_ = layOut();
    SetWindowPos(window_, HWND_TOPMOST, screen.left, screen.bottom - height_, width_, height_, SWP_NOACTIVATE | SWP_SHOWWINDOW);

    dropTarget_ = Microsoft::WRL::Make<DropTarget>(*this);
    RegisterDragDrop(window_, dropTarget_.Get());
    return true;
}

Bar::~Bar()
{
    if (window_)
    {
        RevokeDragDrop(window_);
        SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
        DestroyWindow(window_);
    }
}

RECT Bar::area() const
{
    RECT area;
    GetWindowRect(window_, &area);
    return area;
}

RECT Bar::areaOf(const Slot& slot) const
{
    const RECT bar = area();
    return {bar.left + slot.left, bar.top, bar.left + slot.right, bar.bottom};
}

RECT Bar::areaOfTrayIcon(int icon) const
{
    const Slot* overflow = nullptr;
    for (const Slot& slot : slots_)
    {
        if (slot.part == Part::TrayIcon && slot.index == icon)
            return areaOf(slot);
        if (slot.part == Part::TrayOverflow)
            overflow = &slot;
    }
    return overflow ? areaOf(*overflow) : RECT{};
}

RECT Bar::areaOfApp(int index) const
{
    for (const Slot& slot : slots_)
        if (slot.part == Part::App && slot.index == index)
            return areaOf(slot);
    return area();
}

COLORREF Bar::colorAt(int x) const
{
    const uint32_t color = backdrop_[std::clamp(x, 0, width_ - 1)];
    return RGB(color >> 16 & 0xFF, color >> 8 & 0xFF, color & 0xFF);
}

void Bar::loadBackdrop()
{
    MONITORINFO info{sizeof info};
    GetMonitorInfoW(monitor_, &info);
    const std::vector<BYTE> saved = readBinary(SettingsKey, backdropValue(info.rcMonitor.left, info.rcMonitor.top).c_str());
    const int count = static_cast<int>(saved.size() / sizeof(uint32_t));
    const uint32_t* samples = reinterpret_cast<const uint32_t*>(saved.data());
    backdrop_.assign(width_, shell.theme().dark ? 0x202020 : 0xEEEEEE);
    for (int x = 0; x < width_ && count > 0; x++)
    {
        const double at = std::clamp((x + 0.5) * count / width_ - 0.5, 0.0, count - 1.0);
        const int from = static_cast<int>(at), to = std::min(from + 1, count - 1);
        const uint32_t next = samples[to];
        backdrop_[x] = mix(samples[from], RGB(next >> 16 & 0xFF, next >> 8 & 0xFF, next & 0xFF), static_cast<int>((at - from) * 255));
    }
    InvalidateRect(window_, nullptr, FALSE);
}

void Bar::setFullscreen(bool fullscreen)
{
    if (fullscreen == fullscreen_)
        return;
    fullscreen_ = fullscreen;
    ShowWindow(window_, fullscreen ? SW_HIDE : SW_SHOWNA);
}

void Bar::bringToTop() { SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); }

std::vector<Slot> Bar::layOut() const
{
    std::vector<Slot> slots;
    auto add = [&](Part part, int left, int right) -> Slot& {
        Slot slot;
        slot.part = part;
        slot.left = left;
        slot.right = right;
        return slots.emplace_back(slot);
    };

    add(Part::Start, 0, scale(StartWidth));

    int right = width_;
    auto addRight = [&](Part part, int width) -> Slot& {
        right -= width;
        return add(part, right, right + width);
    };
    if (isPrimary_)
    {
        addRight(Part::ShowDesktop, scale(ShowDesktopWidth));
        if (explorerBar()) // notifications belong to Explorer
            addRight(Part::ActionCenter, scale(ActionCenterWidth));
    }
    const std::wstring clock = clockText();
    addRight(Part::Clock, textSize(clock, textFont_).cx + scale(6)).text = clock;
    if (isPrimary_)
    {
        const std::vector<int> icons = shell.tray().shown(true);
        for (auto icon = icons.rbegin(); icon != icons.rend(); ++icon)
        {
            Slot& slot = addRight(Part::TrayIcon, scale(TrayIconWidth));
            slot.index = *icon;
            slot.iconVersion = shell.tray().icons()[*icon].iconVersion;
        }
        if (!shell.tray().shown(false).empty())
            addRight(Part::TrayOverflow, scale(TrayOverflowWidth));
    }
    if (isPrimary_ && shell.showsDesktopToolbar())
        addRight(Part::DesktopToolbar, scale(DesktopToolbarWidth)).text = shell.desktopName();

    const std::vector<App>& apps = shell.tasks().apps();
    const int first = scale(AppsStart), count = static_cast<int>(apps.size());
    const int pitch = count ? std::min(scale(AppPitch), (right - first) / count) : 0; // if they do not fit, they get narrower
    for (int i = 0; i < count; i++)
    {
        Slot& slot = add(Part::App, first + i * pitch, first + (i + 1) * pitch);
        slot.index = i;
        slot.iconVersion = apps[i].iconVersion;
        slot.windows = static_cast<int>(std::min<size_t>(apps[i].windows.size(), 2)); // more than two look the same
        slot.active = std::find(apps[i].windows.begin(), apps[i].windows.end(), shell.tasks().active()) != apps[i].windows.end();
        slot.flashing = shell.tasks().isFlashing(apps[i]);
        if (const WindowReport* badge = shell.tasks().badgeOf(apps[i]))
            slot.badgeVersion = badge->badgeVersion;
        if (const WindowReport* progress = shell.tasks().progressOf(apps[i]))
        {
            slot.progressState = progress->progressState;
            slot.progress = MulDiv(pitch - scale(2 * LineInset) - std::max(1, scale(1)), progress->progress, 0xFFFF);
        }
    }
    for (int i = 0; i < static_cast<int>(slots.size()); i++)
    {
        slots[i].hovered = i == hover_;
        slots[i].pressed = i == pressed_ && i == hover_;
    }
    return slots;
}

void Bar::refresh()
{
    std::vector<Slot> slots = layOut();
    for (size_t i = 0; i < std::max(slots.size(), slots_.size()); i++)
    {
        const bool isNew = i >= slots_.size(), isGone = i >= slots.size();
        if (!isNew && !isGone && slots[i] == slots_[i])
            continue;
        for (const Slot* slot : {isNew ? nullptr : &slots_[i], isGone ? nullptr : &slots[i]})
        {
            if (!slot)
                continue;
            const RECT area{slot->left, 0, slot->right, height_};
            InvalidateRect(window_, &area, FALSE);
        }
    }
    slots_ = std::move(slots);
}

int Bar::slotAt(int x) const
{
    for (int i = 0; i < static_cast<int>(slots_.size()); i++)
        if (x >= slots_[i].left && x < slots_[i].right)
            return i;
    return -1;
}

void Bar::setHover(int slot)
{
    if (slot == hover_)
        return;
    hover_ = slot;
    refresh();
    shell.hoverChanged(*this, slot < 0 ? nullptr : &slots_[slot]);
}

void Bar::reorderTo(int x)
{
    const int target = slotAt(x);
    if (target < 0 || target == pressed_ || slots_[target].part != Part::App)
        return;
    const int from = slots_[pressed_].index, to = slots_[target].index;
    hover_ = pressed_ = target;
    shell.reorder(from, to);
}

void Bar::mouseMoved(int x)
{
    const Part part = pressed_ >= 0 && pressed_ < static_cast<int>(slots_.size()) ? slots_[pressed_].part : Part::None;
    if ((part == Part::App || part == Part::TrayIcon) && GetCapture() == window_ && std::abs(x - pressedX_) > GetSystemMetrics(SM_CXDRAG) * 2)
        dragging_ = true;
    if (dragging_ && part == Part::App)
        return reorderTo(x);
    if (dragging_)
        return SetCursor(LoadCursorW(nullptr, IDC_HAND)), void();

    TRACKMOUSEEVENT track{sizeof track, TME_LEAVE, window_, 0};
    TrackMouseEvent(&track);
    setHover(slotAt(x));
}

void Bar::mouseReleased(POINT point, WPARAM keys)
{
    const bool wasDragging = dragging_;
    const int pressed = pressed_, slot = point.y >= 0 && point.y < height_ ? slotAt(point.x) : -1;
    const Slot source = pressed >= 0 && pressed < static_cast<int>(slots_.size()) ? slots_[pressed] : Slot{}; // a copy: the click may change the list
    ReleaseCapture();
    if (source.part == Part::TrayIcon)
    {
        if (!wasDragging)
            sendToTray(WM_LBUTTONUP, point);
        else if (slot < 0 || slots_[slot].part == Part::TrayOverflow) // dragged to the arrow or off the bar: it gets hidden
            shell.tray().setPromoted(source.index, false);
    }
    else if (wasDragging)
        shell.reordered();
    else if (pressed >= 0 && pressed == slot)
        shell.clicked(*this, source, keys & MK_SHIFT, (keys & MK_SHIFT) && (keys & MK_CONTROL));
}

bool Bar::sendToTray(UINT message, POINT point)
{
    const int slot = slotAt(point.x);
    if (slot < 0 || slots_[slot].part != Part::TrayIcon)
        return false;
    ClientToScreen(window_, &point);
    shell.tray().sendMouse(slots_[slot].index, message, point);
    return true;
}

void Bar::dragOver(POINT screenPoint)
{
    const int slot = slotAt(screenPoint.x - area().left);
    if (slot == hover_)
        return;
    hover_ = slot;
    refresh();
    SetTimer(window_, DragTimer, DragDelay, nullptr);
}

void Bar::dragLeave()
{
    KillTimer(window_, DragTimer);
    hover_ = -1;
    refresh();
}

LRESULT CALLBACK Bar::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_NCCREATE)
    {
        Bar* created = static_cast<Bar*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        created->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created));
    }
    Bar* bar = reinterpret_cast<Bar*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return bar ? bar->handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Bar::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (message)
    {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
    {
        PAINTSTRUCT info;
        HDC dc = BeginPaint(window_, &info);
        if (!IsRectEmpty(&info.rcPaint))
            paint(dc, info.rcPaint);
        EndPaint(window_, &info);
        return 0;
    }

    case WM_PRINTCLIENT:
        paint(reinterpret_cast<HDC>(wParam), {0, 0, width_, height_});
        return 0;

    case WM_MOUSEMOVE:
        mouseMoved(point.x);
        if (!dragging_)
            sendToTray(message, point);
        return 0;

    case WM_MOUSELEAVE:
        setHover(-1);
        return 0;

    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        pressed_ = slotAt(point.x);
        pressedX_ = point.x;
        SetCapture(window_);
        refresh();
        sendToTray(message, point);
        return 0;

    case WM_LBUTTONUP:
        mouseReleased(point, wParam);
        return 0;

    case WM_RBUTTONDOWN:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
        sendToTray(message, point);
        return 0;

    case WM_MOUSEWHEEL:
    {
        POINT inside = point; // in this message they are screen coordinates
        ScreenToClient(window_, &inside);
        if (const int slot = slotAt(inside.x); slot >= 0 && slots_[slot].part == Part::TrayIcon)
            shell.wheelOverTray(slots_[slot].index, GET_WHEEL_DELTA_WPARAM(wParam));
        return 0;
    }

    case WM_CAPTURECHANGED:
        pressed_ = -1;
        dragging_ = false;
        refresh();
        return 0;

    case WM_MBUTTONUP:
        if (sendToTray(message, point))
            return 0;
        if (const int slot = slotAt(point.x); slot >= 0 && slots_[slot].part == Part::App)
            shell.clicked(*this, Slot(slots_[slot]), true, false);
        return 0;

    case WM_RBUTTONUP:
    {
        if (sendToTray(message, point))
            return 0;
        const int index = slotAt(point.x);
        const Slot slot = index < 0 ? Slot{} : slots_[index];
        const RECT bar = area();
        shell.showMenu(*this, index < 0 ? nullptr : &slot, {bar.left + point.x, bar.top});
        return 0;
    }

    case WM_TIMER:
        KillTimer(window_, DragTimer);
        if (hover_ >= 0 && hover_ < static_cast<int>(slots_.size()) && slots_[hover_].part == Part::App)
            shell.draggedOver(shell.tasks().apps()[slots_[hover_].index]);
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

void Bar::paint(HDC target, const RECT& dirty)
{
    Canvas canvas(target, dirty);
    canvas.backdrop(backdrop_);
    const Theme& theme = shell.theme();
    const int glyph = scale(SmallIconSize);
    for (const Slot& slot : slots_)
    {
        if (slot.right <= dirty.left || slot.left >= dirty.right)
            continue;
        const RECT area{slot.left, 0, slot.right, height_};
        switch (slot.part)
        {
        case Part::App:
            paintApp(canvas, slot);
            break;

        case Part::Start:
            paintButton(canvas, slot, slot.right);
            canvas.image(startLogo(glyph, slot.hovered ? theme.accent : theme.text), (slot.right - glyph) / 2, (height_ - glyph) / 2, glyph);
            break;

        case Part::TrayOverflow:
            paintButton(canvas, slot, slot.right);
            canvas.text(OverflowGlyph, area, smallIconFont_, theme.text);
            break;

        case Part::TrayIcon:
            paintButton(canvas, slot, slot.right);
            if (slot.index < static_cast<int>(shell.tray().icons().size()))
                canvas.image(shell.tray().icons()[slot.index].icon, (slot.left + slot.right - glyph) / 2, (height_ - glyph) / 2, glyph);
            break;

        case Part::ActionCenter:
            paintButton(canvas, slot, slot.right);
            canvas.text(ActionCenterGlyph, area, iconFont_, theme.text);
            break;

        case Part::Clock:
        {
            paintButton(canvas, slot, slot.right);
            const size_t split = slot.text.find(L'\n');
            const int line = scale(18), top = (height_ - 2 * line) / 2 - scale(1);
            canvas.text(slot.text.substr(0, split), {slot.left, top, slot.right, top + line}, textFont_, theme.text);
            canvas.text(slot.text.substr(split + 1), {slot.left, top + line, slot.right, top + 2 * line}, textFont_, theme.text);
            break;
        }

        case Part::DesktopToolbar:
            paintButton(canvas, slot, slot.right);
            canvas.text(slot.text, {slot.left + scale(10), 0, slot.right - scale(16), height_}, textFont_, theme.text,
                        DT_LEFT | DT_END_ELLIPSIS, 210);
            paintMoreArrows(canvas, slot.right - scale(13), scale(7));
            break;

        case Part::ShowDesktop:
            paintButton(canvas, slot, slot.right);
            canvas.fill({slot.left, 0, slot.left + std::max(1, scale(1)), height_}, theme.highlight, 128);
            break;

        default:
            break;
        }
    }
}

void Bar::paintButton(Canvas& canvas, const Slot& slot, int right)
{
    const int tint = slot.pressed ? PressedTint : slot.active ? (slot.hovered ? ActiveHoverTint : ActiveTint) : slot.hovered ? HoverTint : 0;
    if (tint)
        canvas.fill({slot.left, 0, right, height_}, shell.theme().highlight, tint);
}

void Bar::paintApp(Canvas& canvas, const Slot& slot)
{
    // The last pixel is the gap to the next one. With several windows, another button peeks out behind it on the right.
    const Theme& theme = shell.theme();
    const int right = slot.right - std::max(1, scale(1));
    const bool isGroup = slot.windows > 1, isWide = slot.active || slot.hovered;
    const int groupWidth = isGroup && isWide ? scale(3) : 0, gap = std::max(1, scale(1));

    if (slot.progressState)
        paintProgress(canvas, slot, right);
    if (slot.flashing)
        canvas.fill({slot.left, 0, right, height_}, RGB(247, 99, 12), 150);
    else if (groupWidth)
    {
        paintButton(canvas, slot, right - groupWidth - gap);
        canvas.fill({right - groupWidth - gap, 0, right - groupWidth, height_}, theme.highlight, HoverTint / 2);
        canvas.fill({right - groupWidth, 0, right, height_}, theme.highlight, (slot.active ? ActiveTint : HoverTint) * 2 / 3);
    }
    else
        paintButton(canvas, slot, right);

    if (slot.windows)
    {
        constexpr int DimAccent = 190;
        const COLORREF color = slot.flashing ? RGB(247, 99, 12) : slot.progressState ? progressColor(slot.progressState) : theme.accent;
        const int inset = isWide ? 0 : scale(LineInset), top = height_ - scale(LineHeight);
        const int lineLeft = slot.left + inset, lineRight = right - inset;
        const int second = isGroup ? lineRight - (groupWidth ? groupWidth : scale(8)) : lineRight;
        canvas.fill({lineLeft, top, isGroup ? second - gap : lineRight, height_}, color);
        if (isGroup)
        {
            canvas.fill({second - gap, top, second, height_}, color, DimAccent / 2);
            canvas.fill({second, top, lineRight, height_}, color, DimAccent);
        }
    }

    const App& app = shell.tasks().apps()[slot.index];
    const int size = std::min(scale(IconSize), right - slot.left), left = slot.left + (right - slot.left - size) / 2, top = (height_ - size) / 2;
    canvas.image(app.icon, left, top, size);
    if (const WindowReport* badge = shell.tasks().badgeOf(app))
    {
        const int badgeSize = scale(SmallIconSize), overhang = scale(4); // peeks out of the bottom right corner
        canvas.image(badge->badge, left + size - badgeSize + overhang, top + size - badgeSize + overhang, badgeSize);
    }
}

void Bar::paintProgress(Canvas& canvas, const Slot& slot, int right)
{
    const int left = slot.left + scale(LineInset), end = right - scale(LineInset);
    canvas.fill({left, 0, end, height_}, shell.theme().highlight, 24);
    // If it is unknown how much is left, fill it whole, rather than an animation that would mean drawing nonstop.
    const int filled = slot.progressState == TBPF_INDETERMINATE ? end : std::min(left + slot.progress, end);
    canvas.fill({left, 0, filled, height_}, progressColor(slot.progressState), slot.progressState == TBPF_ERROR ? 128 : 77);
}

void Bar::paintMoreArrows(Canvas& canvas, int x, int y)
{
    // Two chevrons (»), drawn by hand like the Windows ones.
    const int unit = std::max(1, scale(1));
    for (int arrow = 0; arrow < 2; arrow++)
        for (int step = 0; step < 5; step++)
        {
            const int left = x + (arrow * 4 + 2 - std::abs(step - 2)) * unit, top = y + step * unit;
            canvas.fill({left, top, left + 2 * unit, top + unit}, shell.theme().text);
        }
}
