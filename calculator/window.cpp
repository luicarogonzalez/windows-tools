// The calculator's window. Everything is drawn by hand with GDI except the expression field, which is a Windows
// EDIT: that way the calculation can be corrected, selected, copied and pasted like any text.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>

#include "expression.h"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "dwmapi.lib")

namespace
{
constexpr wchar_t WindowClass[] = L"CalculatorWindow";
constexpr wchar_t SettingsKey[] = L"Software\\Calculator";
constexpr int EditId = 1;
constexpr int MaxExpressionLength = 1000;
constexpr size_t MaxHistory = 100;

struct Theme
{
    bool dark;
    COLORREF background, number, function, hover, pressed, text, dim, accent, accentText;
};

constexpr Theme DarkTheme{true, RGB(32, 32, 32), RGB(59, 59, 59), RGB(46, 46, 46), RGB(72, 72, 72), RGB(88, 88, 88),
                          RGB(240, 240, 240), RGB(160, 160, 160), RGB(118, 185, 237), RGB(20, 20, 20)};
constexpr Theme LightTheme{false, RGB(243, 243, 243), RGB(255, 255, 255), RGB(233, 233, 233), RGB(218, 218, 218), RGB(200, 200, 200),
                           RGB(27, 27, 27), RGB(96, 96, 96), RGB(0, 90, 158), RGB(255, 255, 255)};

enum class Action
{
    Insert,   // writes the text
    Operator, // the same, but after a result it continues the calculation with it
    Postfix,  // applies to the value before it: 5 → 5²
    Function, // wraps the value before it: 9 → √(9). If there is none, leaves the parenthesis open
    Negate, Decimal, Clear, Backspace, Equals,
    MemoryClear, MemoryRecall, MemoryAdd, MemorySubtract,
    ToggleScientific, ToggleAngle,
};

struct Key
{
    const wchar_t* label;
    Action action;
    const wchar_t* text = L"";
};

constexpr int Rows = 6, ScientificColumns = 3, BasicColumns = 4;

constexpr Key Keys[Rows][ScientificColumns + BasicColumns] = {
    {{L"sin", Action::Function, L"sin("}, {L"cos", Action::Function, L"cos("}, {L"tan", Action::Function, L"tan("},
     {L"C", Action::Clear}, {L"(", Action::Insert, L"("}, {L")", Action::Insert, L")"}, {L"\uE94F", Action::Backspace}},
    {{L"sin⁻¹", Action::Function, L"asin("}, {L"cos⁻¹", Action::Function, L"acos("}, {L"tan⁻¹", Action::Function, L"atan("},
     {L"√", Action::Function, L"√("}, {L"x²", Action::Postfix, L"²"}, {L"%", Action::Postfix, L"%"}, {L"÷", Action::Operator, L"÷"}},
    {{L"ln", Action::Function, L"ln("}, {L"log", Action::Function, L"log("}, {L"eˣ", Action::Function, L"exp("},
     {L"7", Action::Insert, L"7"}, {L"8", Action::Insert, L"8"}, {L"9", Action::Insert, L"9"}, {L"×", Action::Operator, L"×"}},
    {{L"xʸ", Action::Postfix, L"^"}, {L"1/x", Action::Postfix, L"^-1"}, {L"n!", Action::Postfix, L"!"},
     {L"4", Action::Insert, L"4"}, {L"5", Action::Insert, L"5"}, {L"6", Action::Insert, L"6"}, {L"−", Action::Operator, L"-"}},
    {{L"π", Action::Insert, L"π"}, {L"e", Action::Insert, L"ℯ"}, {L"mod", Action::Operator, L" mod "},
     {L"1", Action::Insert, L"1"}, {L"2", Action::Insert, L"2"}, {L"3", Action::Insert, L"3"}, {L"+", Action::Operator, L"+"}},
    {{L"|x|", Action::Function, L"abs("}, {L"x³", Action::Postfix, L"³"}, {L"EXP", Action::Operator, L"E"},
     {L"±", Action::Negate}, {L"0", Action::Insert, L"0"}, {L".", Action::Decimal}, {L"=", Action::Equals}},
};

constexpr Key ScientificKey{L"fx", Action::ToggleScientific};
constexpr Key AngleKey{L"DEG", Action::ToggleAngle};
constexpr Key MemoryKeys[] = {
    {L"MC", Action::MemoryClear}, {L"MR", Action::MemoryRecall}, {L"M+", Action::MemoryAdd}, {L"M−", Action::MemorySubtract}};

struct Slot
{
    const Key* key;
    RECT area;
    bool isSmall; // the ones in the memory row, without a background
};

struct HistoryEntry
{
    std::wstring expression;
    Number value;
    std::wstring result;
};

/// A place in the history: which calculation, and whether it is over the result or over the expression.
struct HistoryHit
{
    int index = -1;
    bool onResult = false;
    bool operator==(const HistoryHit&) const = default;
};

enum MenuCommand : UINT { CopyResult = 1, AlwaysOnTop, ClearHistory };

class Calculator
{
public:
    bool create(HINSTANCE instance, int show);

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK editProc(HWND edit, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);

    int scale(int value) const { return MulDiv(value, dpi_, 96); }

    void loadTheme();
    void loadStyle();
    void createFonts();
    void restoreSettings(int show);
    void saveSettings() const;

    void layOut();
    void addSlot(const Key& key, RECT area, bool isSmall);
    void paint(HDC target);
    void paintSlot(HDC dc, int index);
    void paintHistory(HDC dc);
    void paintResult(HDC dc);

    int slotAt(POINT point) const;
    HistoryHit historyAt(POINT point) const;
    void setHover(int slot, HistoryHit history);
    void showMenu(POINT point);

    std::wstring text() const;
    size_t caret() const;
    void replaceAll(const std::wstring& value);
    void insert(const std::wstring& value);
    void insertOperator(const std::wstring& value);
    bool isEditingChar(wchar_t c);
    void press(const Key& key);
    void continueFromAnswer(bool needsParentheses);
    void applyToOperand(const std::wstring& before, const std::wstring& after);
    void negate();
    void equals();
    void copyResult();
    void changeMemory(bool subtract);

    EvaluationContext context() const;
    void preview();
    void showError(const CalcError& error);
    void refreshAbove();

    HWND window_ = nullptr, edit_ = nullptr;
    WNDPROC originalEditProc_ = nullptr;
    int dpi_ = 96;
    const Theme* theme_ = &LightTheme;
    NumberStyle style_;
    HBRUSH background_ = nullptr;
    HFONT keyFont_ = nullptr, smallFont_ = nullptr, editFont_ = nullptr, iconFont_ = nullptr;

    std::vector<Slot> slots_;
    RECT historyArea_{}, resultArea_{};
    int hoverSlot_ = -1, pressedSlot_ = -1;
    HistoryHit hoverHistory_;
    int historyScroll_ = 0;

    bool scientific_ = false, degrees_ = true, onTop_ = false;
    bool updating_ = false;        // the program is changing the text: no need to react yet
    bool numpadDecimal_ = false;   // the next character comes from the numeric keypad's decimal key
    bool answered_ = false;        // = has just been pressed; whatever is typed next starts another calculation
    Number result_;
    std::wstring error_;
    std::vector<HistoryEntry> history_;
    std::optional<Number> memory_;
};

Calculator calculator;

RECT client(HWND window)
{
    RECT area;
    GetClientRect(window, &area);
    return area;
}

DWORD readSetting(const wchar_t* name, DWORD fallback)
{
    DWORD value, size = sizeof value;
    bool found = RegGetValueW(HKEY_CURRENT_USER, SettingsKey, name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS;
    return found ? value : fallback;
}

void writeSetting(const wchar_t* name, DWORD value)
{
    RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey, name, REG_DWORD, &value, sizeof value);
}

void fill(HDC dc, const RECT& area, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, &area, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void draw(HDC dc, const std::wstring& text, RECT area, COLORREF color, UINT format)
{
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &area, format | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

int textWidth(HDC dc, const std::wstring& text)
{
    SIZE size{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    return size.cx;
}

HFONT font(int height, const wchar_t* face = L"Segoe UI", int weight = FW_NORMAL)
{
    return CreateFontW(-height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}

bool Calculator::create(HINSTANCE instance, int show)
{
    WNDCLASSEXW type{sizeof type};
    type.lpfnWndProc = windowProc;
    type.hInstance = instance;
    type.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = WindowClass;
    if (!RegisterClassExW(&type))
        return false;

    HWND other = FindWindowW(WindowClass, nullptr);
    if (!CreateWindowExW(0, WindowClass, L"Calculator", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                         336, 560, nullptr, nullptr, instance, nullptr))
        return false;

    restoreSettings(show);
    if (other) // so that a second calculator does not land right on top of the first
    {
        RECT area;
        GetWindowRect(window_, &area);
        SetWindowPos(window_, nullptr, area.left + scale(28), area.top + scale(28), 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    }
    SetForegroundWindow(window_);
    return true;
}

LRESULT CALLBACK Calculator::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_NCCREATE)
        calculator.window_ = window;
    return calculator.handle(message, wParam, lParam);
}

LRESULT Calculator::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (message)
    {
    case WM_CREATE:
        dpi_ = GetDpiForWindow(window_);
        edit_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_RIGHT | ES_AUTOHSCROLL, 0, 0, 0, 0, window_,
                                reinterpret_cast<HMENU>(INT_PTR{EditId}), nullptr, nullptr);
        SendMessageW(edit_, EM_LIMITTEXT, MaxExpressionLength, 0);
        originalEditProc_ = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(edit_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(editProc)));
        loadTheme();
        loadStyle();
        createFonts();
        return 0;

    case WM_SIZE:
        layOut();
        return 0;

    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize = {scale(scientific_ ? 460 : 270), scale(430)};
        return 0;

    case WM_DPICHANGED:
    {
        dpi_ = HIWORD(wParam);
        createFonts();
        const RECT& area = *reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(window_, nullptr, area.left, area.top, area.right - area.left, area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE);
        layOut();
        return 0;
    }

    case WM_SETTINGCHANGE:
        loadTheme();
        loadStyle();
        InvalidateRect(window_, nullptr, TRUE);
        return 0;

    case WM_SETFOCUS:
        SetFocus(edit_);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
    {
        PAINTSTRUCT paintInfo;
        HDC dc = BeginPaint(window_, &paintInfo);
        paint(dc);
        EndPaint(window_, &paintInfo);
        return 0;
    }

    case WM_PRINTCLIENT:
        paint(reinterpret_cast<HDC>(wParam));
        return 0;

    case WM_CTLCOLOREDIT:
    {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, answered_ ? theme_->dim : theme_->text);
        SetBkColor(dc, theme_->background);
        return reinterpret_cast<LRESULT>(background_);
    }

    case WM_COMMAND:
        if (LOWORD(wParam) == EditId && HIWORD(wParam) == EN_CHANGE && !updating_)
        {
            answered_ = false;
            preview();
        }
        return 0;

    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track{sizeof track, TME_LEAVE, window_, 0};
        TrackMouseEvent(&track);
        setHover(slotAt(point), historyAt(point));
        return 0;
    }

    case WM_MOUSELEAVE:
        setHover(-1, {});
        return 0;

    case WM_LBUTTONDOWN:
        pressedSlot_ = slotAt(point);
        if (pressedSlot_ >= 0)
        {
            SetCapture(window_);
            InvalidateRect(window_, &slots_[pressedSlot_].area, FALSE);
        }
        else if (HistoryHit hit = historyAt(point); hit.index >= 0)
        {
            const HistoryEntry entry = history_[hit.index];
            if (hit.onResult && !answered_)
                insert(format(entry.value, style_, false));
            else
                replaceAll(hit.onResult ? format(entry.value, style_, false) : entry.expression);
        }
        return 0;

    case WM_LBUTTONUP:
        if (int slot = pressedSlot_; slot >= 0)
        {
            ReleaseCapture(); // leaves pressedSlot_ at -1
            if (slot == slotAt(point))
                press(*slots_[slot].key);
        }
        return 0;

    case WM_CAPTURECHANGED:
        if (pressedSlot_ >= 0 && pressedSlot_ < static_cast<int>(slots_.size()))
            InvalidateRect(window_, &slots_[pressedSlot_].area, FALSE);
        pressedSlot_ = -1;
        return 0;

    case WM_MOUSEWHEEL:
        historyScroll_ += GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? 1 : -1;
        historyScroll_ = std::clamp(historyScroll_, 0, std::max(0, static_cast<int>(history_.size()) - 1));
        refreshAbove();
        return 0;

    case WM_CONTEXTMENU:
        if (reinterpret_cast<HWND>(wParam) != edit_)
            showMenu(point);
        return 0;

    case WM_DESTROY:
        saveSettings();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK Calculator::editProc(HWND edit, UINT message, WPARAM wParam, LPARAM lParam)
{
    Calculator& self = calculator;
    switch (message)
    {
    case WM_KEYDOWN:
        self.numpadDecimal_ = wParam == VK_DECIMAL;
        if (wParam == VK_LEFT || wParam == VK_RIGHT || wParam == VK_HOME || wParam == VK_END || wParam == VK_DELETE)
            self.answered_ = false; // about to correct the calculation
        break;

    case WM_LBUTTONDOWN:
        self.answered_ = false;
        break;

    case WM_CHAR:
        if (self.isEditingChar(static_cast<wchar_t>(wParam)))
            break;
        return 0;

    case WM_COPY:
    {
        DWORD start, end;
        SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start), reinterpret_cast<LPARAM>(&end));
        if (start != end)
            break;
        self.copyResult();
        return 0;
    }

    case WM_PASTE:
        if (self.answered_)
            SendMessageW(edit, EM_SETSEL, 0, -1);
        break;
    }
    return CallWindowProcW(self.originalEditProc_, edit, message, wParam, lParam);
}

void Calculator::loadTheme()
{
    DWORD light = 1, size = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
                 RRF_RT_REG_DWORD, nullptr, &light, &size);
    theme_ = light ? &LightTheme : &DarkTheme;

    BOOL dark = theme_->dark;
    DwmSetWindowAttribute(window_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    if (background_)
        DeleteObject(background_);
    background_ = CreateSolidBrush(theme_->background);
}

void Calculator::loadStyle()
{
    wchar_t buffer[8];
    style_ = {};
    if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SDECIMAL, buffer, ARRAYSIZE(buffer)) > 1)
        style_.decimal = buffer[0];
    if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_STHOUSAND, buffer, ARRAYSIZE(buffer)) > 1)
        style_.group = buffer[0];
}

void Calculator::createFonts()
{
    for (HFONT old : {keyFont_, smallFont_, editFont_, iconFont_})
        if (old)
            DeleteObject(old);
    keyFont_ = font(scale(18));
    smallFont_ = font(scale(14));
    editFont_ = font(scale(18));
    iconFont_ = font(scale(16), L"Segoe MDL2 Assets");
    SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(editFont_), FALSE);
}

void Calculator::restoreSettings(int show)
{
    scientific_ = readSetting(L"Scientific", 0) != 0;
    degrees_ = readSetting(L"Radians", 0) == 0;
    onTop_ = readSetting(L"AlwaysOnTop", 0) != 0;
    if (onTop_)
        SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    WINDOWPLACEMENT placement{sizeof placement};
    GetWindowPlacement(window_, &placement);
    RECT& area = placement.rcNormalPosition;
    int width = static_cast<int>(readSetting(L"Width", scale(336))), height = static_cast<int>(readSetting(L"Height", scale(560)));
    area.left = static_cast<int>(readSetting(L"X", area.left));
    area.top = static_cast<int>(readSetting(L"Y", area.top));
    area.right = area.left + width;
    area.bottom = area.top + height;
    placement.showCmd = show;
    SetWindowPlacement(window_, &placement); // brings it back on screen if the monitor it was on no longer exists
}

void Calculator::saveSettings() const
{
    WINDOWPLACEMENT placement{sizeof placement};
    GetWindowPlacement(window_, &placement);
    const RECT& area = placement.rcNormalPosition;
    writeSetting(L"X", static_cast<DWORD>(area.left));
    writeSetting(L"Y", static_cast<DWORD>(area.top));
    writeSetting(L"Width", static_cast<DWORD>(area.right - area.left));
    writeSetting(L"Height", static_cast<DWORD>(area.bottom - area.top));
    writeSetting(L"Scientific", scientific_);
    writeSetting(L"Radians", !degrees_);
    writeSetting(L"AlwaysOnTop", onTop_);
}

void Calculator::addSlot(const Key& key, RECT area, bool isSmall)
{
    int gap = scale(1);
    InflateRect(&area, -gap, -gap);
    slots_.push_back({&key, area, isSmall});
}

void Calculator::layOut()
{
    RECT area = client(window_);
    int margin = scale(4), left = margin, width = area.right - 2 * margin;
    int keyHeight = std::max(scale(36), static_cast<int>(area.bottom) * 9 / 100);
    int keysTop = area.bottom - margin - Rows * keyHeight;
    int memoryTop = keysTop - scale(34);
    int resultTop = memoryTop - scale(54);
    int editTop = resultTop - scale(28);

    slots_.clear();
    hoverSlot_ = pressedSlot_ = -1;

    std::vector<const Key*> memoryRow{&ScientificKey};
    if (scientific_)
        memoryRow.push_back(&AngleKey);
    for (const Key& key : MemoryKeys)
        memoryRow.push_back(&key);
    int count = static_cast<int>(memoryRow.size());
    for (int i = 0; i < count; i++)
        addSlot(*memoryRow[i], {left + i * width / count, memoryTop, left + (i + 1) * width / count, keysTop}, true);

    int firstColumn = scientific_ ? 0 : ScientificColumns, columns = ScientificColumns + BasicColumns - firstColumn;
    for (int row = 0; row < Rows; row++)
        for (int column = 0; column < columns; column++)
            addSlot(Keys[row][firstColumn + column],
                    {left + column * width / columns, keysTop + row * keyHeight, left + (column + 1) * width / columns, keysTop + (row + 1) * keyHeight}, false);

    int side = scale(12);
    historyArea_ = {side, scale(4), area.right - side, editTop - scale(4)};
    resultArea_ = {side, resultTop, area.right - side, memoryTop};
    MoveWindow(edit_, side, editTop, area.right - 2 * side, resultTop - editTop, TRUE);
    InvalidateRect(window_, nullptr, FALSE);
}

void Calculator::paint(HDC target)
{
    RECT area = client(window_);
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, area.right, area.bottom);
    HGDIOBJ oldBitmap = SelectObject(dc, bitmap), oldFont = SelectObject(dc, keyFont_);
    SetBkMode(dc, TRANSPARENT);

    fill(dc, area, theme_->background);
    paintHistory(dc);
    paintResult(dc);
    for (int i = 0; i < static_cast<int>(slots_.size()); i++)
        paintSlot(dc, i);

    BitBlt(target, 0, 0, area.right, area.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

void Calculator::paintSlot(HDC dc, int index)
{
    const Slot& slot = slots_[index];
    const Key& key = *slot.key;
    bool isEquals = key.action == Action::Equals, isHover = index == hoverSlot_, isPressed = index == pressedSlot_;
    bool isDigit = key.label[0] >= L'0' && key.label[0] <= L'9' && key.label[1] == L'\0';
    bool isNumber = isDigit || key.action == Action::Decimal || key.action == Action::Negate;

    COLORREF color = isNumber ? theme_->number : theme_->function;
    if (slot.isSmall)
        color = theme_->background;
    if (isHover || isPressed)
        color = isPressed ? theme_->pressed : theme_->hover;
    if (isEquals && !isPressed)
        color = theme_->accent;
    fill(dc, slot.area, color);

    std::wstring label = key.label;
    if (key.action == Action::Decimal)
        label = style_.decimal;
    else if (key.action == Action::ToggleAngle && !degrees_)
        label = L"RAD";

    bool needsMemory = key.action == Action::MemoryClear || key.action == Action::MemoryRecall;
    bool isOn = key.action == Action::ToggleScientific && scientific_;
    COLORREF textColor = theme_->text;
    if (isEquals && !isPressed)
        textColor = theme_->accentText;
    else if (needsMemory && !memory_)
        textColor = theme_->hover;
    else if (isOn)
        textColor = theme_->accent;
    SelectObject(dc, key.action == Action::Backspace ? iconFont_ : slot.isSmall ? smallFont_ : keyFont_);
    draw(dc, label, slot.area, textColor, DT_CENTER);
}

void Calculator::paintHistory(HDC dc)
{
    SelectObject(dc, smallFont_);
    int rowHeight = scale(24);
    RECT row = historyArea_;
    for (int i = static_cast<int>(history_.size()) - 1 - historyScroll_; i >= 0 && row.bottom - rowHeight >= historyArea_.top; i--)
    {
        row.top = row.bottom - rowHeight;
        const HistoryEntry& entry = history_[i];
        RECT expression = row;
        expression.right = std::max(expression.left, expression.right - textWidth(dc, entry.result));
        bool isHover = hoverHistory_.index == i;
        draw(dc, entry.result, row, isHover && hoverHistory_.onResult ? theme_->accent : theme_->text, DT_RIGHT | DT_END_ELLIPSIS);
        draw(dc, entry.expression + L" =  ", expression, isHover && !hoverHistory_.onResult ? theme_->accent : theme_->dim, DT_RIGHT | DT_END_ELLIPSIS);
        row.bottom = row.top;
    }
}

void Calculator::paintResult(HDC dc)
{
    RECT area = resultArea_;
    if (memory_)
    {
        SelectObject(dc, smallFont_);
        RECT note = area;
        note.bottom = note.top + scale(16);
        draw(dc, L"M: " + format(*memory_, style_, true), note, theme_->dim, DT_LEFT | DT_END_ELLIPSIS);
        area.top = note.bottom;
    }
    if (!error_.empty())
    {
        SelectObject(dc, keyFont_);
        draw(dc, error_, area, theme_->dim, DT_RIGHT | DT_END_ELLIPSIS);
        return;
    }

    std::wstring shown = format(result_, style_, true);
    int height = std::min(scale(38), static_cast<int>(area.bottom - area.top)), available = area.right - area.left;
    while (true) // shrinks the text until it fits: the width is not exactly proportional to the height
    {
        HFONT resultFont = font(height, L"Segoe UI", FW_SEMIBOLD);
        SelectObject(dc, resultFont);
        int width = textWidth(dc, shown);
        bool fits = width <= available || height <= scale(8);
        if (fits)
            draw(dc, shown, area, answered_ ? theme_->text : theme_->dim, DT_RIGHT | DT_END_ELLIPSIS);
        SelectObject(dc, keyFont_);
        DeleteObject(resultFont);
        if (fits)
            return;
        height = std::max(scale(8), std::min(height - 1, height * available / width));
    }
}

int Calculator::slotAt(POINT point) const
{
    for (size_t i = 0; i < slots_.size(); i++)
        if (PtInRect(&slots_[i].area, point))
            return static_cast<int>(i);
    return -1;
}

HistoryHit Calculator::historyAt(POINT point) const
{
    if (!PtInRect(&historyArea_, point))
        return {};
    int row = (historyArea_.bottom - 1 - point.y) / scale(24);
    int index = static_cast<int>(history_.size()) - 1 - historyScroll_ - row;
    if (index < 0 || historyArea_.bottom - (row + 1) * scale(24) < historyArea_.top)
        return {};

    HDC dc = GetDC(window_);
    HGDIOBJ old = SelectObject(dc, smallFont_);
    int width = textWidth(dc, history_[index].result);
    SelectObject(dc, old);
    ReleaseDC(window_, dc);
    return {index, point.x >= historyArea_.right - width};
}

void Calculator::setHover(int slot, HistoryHit history)
{
    if (slot != hoverSlot_)
    {
        for (int changed : {slot, hoverSlot_})
            if (changed >= 0)
                InvalidateRect(window_, &slots_[changed].area, FALSE);
        hoverSlot_ = slot;
    }
    if (history != hoverHistory_)
    {
        hoverHistory_ = history;
        InvalidateRect(window_, &historyArea_, FALSE);
    }
}

void Calculator::showMenu(POINT point)
{
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, CopyResult, L"Copy result\tCtrl+C");
    AppendMenuW(menu, MF_STRING | (onTop_ ? MF_CHECKED : 0), AlwaysOnTop, L"Always on top");
    AppendMenuW(menu, MF_STRING | (history_.empty() ? MF_GRAYED : 0), ClearHistory, L"Clear history");
    UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, window_, nullptr);
    DestroyMenu(menu);

    if (command == CopyResult)
        copyResult();
    else if (command == AlwaysOnTop)
    {
        onTop_ = !onTop_;
        SetWindowPos(window_, onTop_ ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    }
    else if (command == ClearHistory)
    {
        history_.clear();
        historyScroll_ = 0;
        hoverHistory_ = {};
        refreshAbove();
    }
}

std::wstring Calculator::text() const
{
    std::wstring value(GetWindowTextLengthW(edit_) + 1, L'\0');
    value.resize(GetWindowTextW(edit_, value.data(), static_cast<int>(value.size())));
    return value;
}

size_t Calculator::caret() const
{
    DWORD start = 0;
    SendMessageW(edit_, EM_GETSEL, reinterpret_cast<WPARAM>(&start), 0);
    return start;
}

void Calculator::replaceAll(const std::wstring& value)
{
    SendMessageW(edit_, EM_SETSEL, 0, -1);
    insert(value);
}

void Calculator::insert(const std::wstring& value)
{
    SendMessageW(edit_, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(value.c_str())); // reports it with EN_CHANGE
}

/// Handles a character typed in the field. Returns whether the field itself should process it.
bool Calculator::isEditingChar(wchar_t c)
{
    if (c == L'\r' || c == L'=')
    {
        equals();
        return false;
    }
    if (c == VK_ESCAPE)
    {
        replaceAll(L"");
        return false;
    }
    if (c < L' ')
        return true; // Ctrl+C, Ctrl+V, backspace...

    if (numpadDecimal_)
        c = style_.decimal;
    numpadDecimal_ = false;

    std::wstring typed(1, c);
    if (c == L'*')
        typed = L"×";
    else if (c == L'/')
        typed = L"÷";
    else if (c == L'x' || c == L'X') // except in "exp"
    {
        size_t position = caret();
        std::wstring current = text();
        if (position == 0 || (current[position - 1] != L'e' && current[position - 1] != L'E'))
            typed = L"×";
    }

    bool isOperator = std::wstring_view(L"+-×÷").find(typed[0]) != std::wstring_view::npos;
    if (answered_)
    {
        if (isOperator)
            continueFromAnswer(false);
        else if (std::wstring_view(L"^%!²³").find(typed[0]) != std::wstring_view::npos)
            continueFromAnswer(true);
        else
            SendMessageW(edit_, EM_SETSEL, 0, -1);
    }
    if (isOperator)
        insertOperator(typed);
    else
        insert(typed);
    return false;
}

/// Puts the last result in the field, ready to keep working with it.
void Calculator::continueFromAnswer(bool needsParentheses)
{
    std::wstring answer = format(result_, style_, false);
    if (needsParentheses && result_.negative)
        answer = L"(" + answer + L")"; // -2 squared is 4, but -2² is -4
    replaceAll(answer);
}

/// Writes an operator. If there was another one right before, replaces it, unless the '-' can be a sign: 5×-3.
void Calculator::insertOperator(const std::wstring& value)
{
    size_t end = caret(), start = end;
    std::wstring left = text().substr(0, end);
    std::wstring_view replaced = value == L"-" ? L"+" : value == L"E" ? L"" : L"+-×÷";
    while (start > 0 && replaced.find(left[start - 1]) != std::wstring_view::npos)
        start--;
    if (start < end)
        SendMessageW(edit_, EM_SETSEL, start, end);
    insert(value);
}

/// Wraps the value right before the cursor, with its sign. If there is none, only writes before.
void Calculator::applyToOperand(const std::wstring& before, const std::wstring& after)
{
    size_t end = caret();
    std::wstring left = text().substr(0, end);
    size_t start = lastOperandStart(left, style_);
    if (start == end)
    {
        insert(before);
        return;
    }

    bool isNegative = start > 0 && isSign(left, start - 1);
    if (isNegative)
        start--;
    std::wstring operand = left.substr(start);
    if (isNegative && before.empty())
        operand = L"(" + operand + L")";
    SendMessageW(edit_, EM_SETSEL, start, end);
    insert(before + operand + after);
}

void Calculator::negate()
{
    size_t end = caret();
    std::wstring left = text().substr(0, end);
    size_t start = lastOperandStart(left, style_);
    if (start == end)
    {
        insert(L"-");
        return;
    }
    bool isNegative = start > 0 && isSign(left, start - 1);
    SendMessageW(edit_, EM_SETSEL, isNegative ? start - 1 : start, end);
    insert((isNegative ? L"" : L"-") + left.substr(start));
}

void Calculator::press(const Key& key)
{
    SetFocus(edit_);
    switch (key.action)
    {
    case Action::Insert:
        if (answered_)
            replaceAll(key.text);
        else
            insert(key.text);
        break;
    case Action::Decimal:
        if (answered_)
            replaceAll(std::wstring(1, style_.decimal));
        else
            insert(std::wstring(1, style_.decimal));
        break;
    case Action::Operator:
        if (answered_)
            continueFromAnswer(false);
        insertOperator(key.text);
        break;
    case Action::Postfix:
        if (answered_)
            continueFromAnswer(false);
        applyToOperand(L"", key.text);
        break;
    case Action::Function:
        if (answered_)
            continueFromAnswer(false);
        applyToOperand(key.text, L")");
        break;
    case Action::Negate:
        if (answered_)
            continueFromAnswer(false);
        negate();
        break;
    case Action::Clear:
        replaceAll(L"");
        break;
    case Action::Backspace:
        SendMessageW(edit_, WM_CHAR, VK_BACK, 0);
        break;
    case Action::Equals:
        equals();
        break;
    case Action::MemoryClear:
        memory_.reset();
        InvalidateRect(window_, nullptr, FALSE);
        break;
    case Action::MemoryRecall:
        if (!memory_)
            break;
        if (answered_)
            replaceAll(format(*memory_, style_, false));
        else
            insert(format(*memory_, style_, false));
        break;
    case Action::MemoryAdd:
        changeMemory(false);
        break;
    case Action::MemorySubtract:
        changeMemory(true);
        break;
    case Action::ToggleAngle:
        degrees_ = !degrees_;
        if (!answered_)
            preview();
        InvalidateRect(window_, nullptr, FALSE);
        break;
    case Action::ToggleScientific:
    {
        RECT area;
        GetWindowRect(window_, &area);
        int width = area.right - area.left, all = ScientificColumns + BasicColumns;
        width = scientific_ ? width * BasicColumns / all : width * all / BasicColumns;
        scientific_ = !scientific_;
        if (IsZoomed(window_))
            layOut();
        else
            SetWindowPos(window_, nullptr, 0, 0, width, area.bottom - area.top, SWP_NOMOVE | SWP_NOZORDER);
        break;
    }
    }
}

EvaluationContext Calculator::context() const
{
    EvaluationContext context{style_, degrees_, {}};
    auto remember = [&](const Number& value) {
        Number magnitude = value.negative ? -value : value;
        std::wstring shown = format(magnitude, style_, false);
        if (!(evaluate(shown, {style_}) == magnitude.rounded(32))) // if it can be seen in full there is nothing to remember
            context.known.push_back({shown, magnitude});
    };
    for (const HistoryEntry& entry : history_)
        remember(entry.value);
    if (memory_)
        remember(*memory_);
    return context;
}

/// Shows the result while typing. If the end of the calculation is missing, leaves the previous one.
void Calculator::preview()
{
    std::wstring expression = text();
    try
    {
        result_ = expression.empty() ? Number() : evaluate(expression, context());
        error_.clear();
    }
    catch (const CalcError& error)
    {
        if (!error.incomplete)
            error_ = error.message;
    }
    refreshAbove();
}

void Calculator::equals()
{
    std::wstring expression = text();
    if (answered_ || expression.empty())
        return;
    try
    {
        result_ = evaluate(expression, context());
        error_.clear();
    }
    catch (const CalcError& error)
    {
        showError(error);
        return;
    }
    if (history_.size() == MaxHistory)
        history_.erase(history_.begin());
    history_.push_back({expression, result_, format(result_, style_, true)});
    historyScroll_ = 0;
    answered_ = true;
    SendMessageW(edit_, EM_SETSEL, expression.size(), expression.size());
    InvalidateRect(edit_, nullptr, TRUE);
    refreshAbove();
}

void Calculator::changeMemory(bool subtract)
{
    try
    {
        std::wstring expression = text();
        Number value = answered_ || expression.empty() ? result_ : evaluate(expression, context());
        memory_ = addClean(memory_.value_or(Number()), subtract ? -value : value);
        InvalidateRect(window_, nullptr, FALSE);
    }
    catch (const CalcError& error)
    {
        showError(error);
    }
}

void Calculator::showError(const CalcError& error)
{
    error_ = error.message;
    refreshAbove();
}

void Calculator::copyResult()
{
    if (!error_.empty() || !OpenClipboard(window_))
        return;
    std::wstring value = format(result_, style_, false);
    size_t bytes = (value.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes))
    {
        memcpy(GlobalLock(memory), value.c_str(), bytes);
        GlobalUnlock(memory);
        EmptyClipboard();
        if (!SetClipboardData(CF_UNICODETEXT, memory))
            GlobalFree(memory);
    }
    CloseClipboard();
}

/// Redraws the history and the result, without touching the keys.
void Calculator::refreshAbove()
{
    InvalidateRect(window_, &historyArea_, FALSE);
    InvalidateRect(window_, &resultArea_, FALSE);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show)
{
    if (!calculator.create(instance, show))
        return 1;
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
