namespace QuickSearch;

/// <summary>
/// Base of the hand-drawn parts. They never take the focus, so that it is possible to keep typing after
/// clicking on them.
/// </summary>
internal abstract class Surface : Control
{
    protected static readonly Font Normal = new("Segoe UI", 9.75f);
    protected static readonly Font Small = new("Segoe UI", 9f);
    protected static readonly Font Strong = new("Segoe UI Semibold", 9.75f);
    protected static readonly Font Title = new("Segoe UI", 13.5f);
    protected static readonly Font Glyphs = new("Segoe MDL2 Assets", 10.5f); // the line icons of Windows 10
    protected static readonly Font SmallGlyphs = new("Segoe MDL2 Assets", 7.5f);

    protected const TextFormatFlags OneLine =
        TextFormatFlags.SingleLine | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPadding;

    protected Surface()
    {
        SetStyle(ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.UserPaint | ControlStyles.ResizeRedraw, true);
        SetStyle(ControlStyles.Selectable, false);
        TabStop = false;
    }

    /// <summary>Converts a measurement meant for a 100% screen to this one's scale.</summary>
    protected int Px(int size) => LogicalToDeviceUnits(size);

    protected static void Fill(Graphics graphics, Rectangle area, Color color)
    {
        using SolidBrush brush = new(color);
        graphics.FillRectangle(brush, area);
    }

    protected static int Measure(Graphics graphics, string text, Font font) =>
        TextRenderer.MeasureText(graphics, text, font, new Size(int.MaxValue, int.MaxValue), TextFormatFlags.NoPrefix | TextFormatFlags.NoPadding).Width;
}
