using Microsoft.Win32;

namespace QuickSearch;

/// <summary>Colors that follow Windows' light or dark mode and its accent color.</summary>
/// <param name="Background">Background of the list and the tabs.</param>
/// <param name="Card">Background of the details pane.</param>
internal sealed record Theme(bool IsDark, Color Background, Color Card, Color Text, Color Dim, Color Hover, Color Line, Color Accent)
{
    /// <summary>Background of the selected row.</summary>
    public Color Selection => Blend(Accent, Background, IsDark ? 0.45 : 0.25);

    /// <summary>The accent, lightened or darkened as needed to be readable as text on the background.</summary>
    public Color AccentText => Blend(Accent, IsDark ? Color.White : Color.Black, 0.6);

    public static Theme Current { get; private set; } = Load();

    public static Theme Load()
    {
        bool light = Registry.GetValue(@"HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize", "AppsUseLightTheme", 1) is not 0;
        Color accent = Color.FromArgb(0, 120, 215);
        if (Registry.GetValue(@"HKEY_CURRENT_USER\Software\Microsoft\Windows\DWM", "AccentColor", null) is int value) // 0xAABBGGRR
            accent = Color.FromArgb(value & 0xFF, (value >> 8) & 0xFF, (value >> 16) & 0xFF);

        return Current = light
            ? new Theme(false, Color.FromArgb(243, 243, 243), Color.White, Color.Black, Color.FromArgb(96, 96, 96),
                Color.FromArgb(225, 225, 225), Color.FromArgb(210, 210, 210), accent)
            : new Theme(true, Color.FromArgb(31, 31, 31), Color.FromArgb(43, 43, 43), Color.White, Color.FromArgb(165, 165, 165),
                Color.FromArgb(56, 56, 56), Color.FromArgb(70, 70, 70), accent);
    }

    private static Color Blend(Color a, Color b, double amount) => Color.FromArgb(
        (int)(a.R * amount + b.R * (1 - amount)),
        (int)(a.G * amount + b.G * (1 - amount)),
        (int)(a.B * amount + b.B * (1 - amount)));
}
