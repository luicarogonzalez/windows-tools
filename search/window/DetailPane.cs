namespace QuickSearch;

/// <summary>An action on a result, with its Segoe MDL2 Assets icon.</summary>
internal sealed record ResultAction(string Glyph, string Text, Action Run);

/// <summary>The pane on the right: a large icon, details of the chosen result and what can be done with it.</summary>
internal sealed class DetailPane : Surface
{
    private const int ActionHeight = 36, ItemHeight = 32, HeadingHeight = 30;

    private ResultRow? _row;
    private List<ResultAction> _actions = [];
    private List<JumpGroup> _groups = [];
    private readonly List<(Rectangle Area, Action Run)> _buttons = []; // what can be clicked, as it was drawn
    private int _hover = -1;

    public event Action<JumpItem>? ItemOpened;

    /// <param name="groups">What the application offers to open. Whatever fits is shown.</param>
    public void Show(ResultRow? row, List<ResultAction> actions, List<JumpGroup> groups)
    {
        _row = row;
        _actions = actions;
        _groups = groups;
        _buttons.Clear(); // until the new content is drawn there is nothing to click
        _hover = -1;
        Invalidate();
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        Theme theme = Theme.Current;
        Graphics graphics = e.Graphics;
        Fill(graphics, ClientRectangle, theme.Background);
        Rectangle card = Rectangle.FromLTRB(Px(6), Px(4), Width - Px(12), Height - Px(12));
        Fill(graphics, card, theme.Card);
        _buttons.Clear();

        const TextFormatFlags centered = TextFormatFlags.HorizontalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.EndEllipsis;
        if (_row is null)
        {
            TextRenderer.DrawText(graphics, "Type to search for apps, documents and folders on all your drives", Normal,
                Rectangle.Inflate(card, -Px(40), -Px(120)), theme.Dim, centered | TextFormatFlags.WordBreak);
            return;
        }

        int icon = ShellIcons.PixelSize(IconSize.Huge);
        int top = card.Top + Px(28);
        ShellIcons.Draw(graphics, _row.Icon, IconSize.Huge, card.Left + (card.Width - icon) / 2, top);
        top += icon + Px(12);

        // A name without spaces does not wrap by itself, so it is limited to one line with an ellipsis.
        Rectangle inner = Rectangle.Inflate(card, -Px(24), 0);
        TextRenderer.DrawText(graphics, _row.Name, Title, new Rectangle(inner.Left, top, inner.Width, Px(28)), theme.Text, centered | TextFormatFlags.SingleLine);
        top += Px(30);
        TextRenderer.DrawText(graphics, _row.KindName, Normal, new Rectangle(inner.Left, top, inner.Width, Px(20)), theme.Dim, centered | TextFormatFlags.SingleLine);
        top = PaintLine(graphics, theme, card, top + Px(34));

        if (_row.Folder.Length > 0)
        {
            top = PaintField(graphics, theme, inner, top, "Location", _row.Folder, TextFormatFlags.PathEllipsis);
            if (_row.Details is { } details)
            {
                top = PaintField(graphics, theme, inner, top, "Modified", $"{details.Modified:d} {details.Modified:t}", TextFormatFlags.EndEllipsis);
                if (details.Size is not null)
                    top = PaintField(graphics, theme, inner, top, "Size", details.FormatSize(), TextFormatFlags.EndEllipsis);
            }
            top = PaintLine(graphics, theme, card, top + Px(8));
        }

        foreach (ResultAction action in _actions)
        {
            Rectangle area = AddButton(graphics, theme, new Rectangle(card.Left, top, card.Width, Px(ActionHeight)), action.Run);
            TextRenderer.DrawText(graphics, action.Glyph, Glyphs, new Rectangle(inner.Left, area.Top, Px(24), area.Height), theme.AccentText, OneLine);
            TextRenderer.DrawText(graphics, action.Text, Normal, Rectangle.FromLTRB(inner.Left + Px(32), area.Top, inner.Right, area.Bottom), theme.Text, OneLine);
            top = area.Bottom;
        }
        PaintGroups(graphics, theme, card, inner, top + Px(4));
    }

    private void PaintGroups(Graphics graphics, Theme theme, Rectangle card, Rectangle inner, int top)
    {
        int bottom = card.Bottom - Px(6), icon = ShellIcons.PixelSize(IconSize.Small);
        foreach (JumpGroup group in _groups)
        {
            if (top + Px(9 + HeadingHeight + ItemHeight) > bottom)
                return;
            top = PaintLine(graphics, theme, card, top);
            TextRenderer.DrawText(graphics, group.Title, Strong, new Rectangle(inner.Left, top, inner.Width, Px(HeadingHeight)), theme.Dim, OneLine);
            top += Px(HeadingHeight);
            foreach (JumpItem item in group.Items)
            {
                if (top + Px(ItemHeight) > bottom)
                    return;
                Rectangle area = AddButton(graphics, theme, new Rectangle(card.Left, top, card.Width, Px(ItemHeight)), () => ItemOpened?.Invoke(item));
                ShellIcons.Draw(graphics, item.Icon, IconSize.Small, inner.Left, area.Top + (area.Height - icon) / 2);

                // The name first; the path, in whatever is left.
                int left = inner.Left + Px(32), width = Math.Min(Measure(graphics, item.Name, Normal), inner.Right - left);
                TextRenderer.DrawText(graphics, item.Name, Normal, new Rectangle(left, area.Top, width, area.Height), theme.Text, OneLine);
                left += width + Px(10);
                if (item.Hint.Length > 0 && inner.Right - left > Px(60))
                    TextRenderer.DrawText(graphics, item.Hint, Small, Rectangle.FromLTRB(left, area.Top, inner.Right, area.Bottom), theme.Dim, OneLine | TextFormatFlags.PathEllipsis);
                top = area.Bottom;
            }
            top += Px(4);
        }
    }

    private Rectangle AddButton(Graphics graphics, Theme theme, Rectangle area, Action run)
    {
        if (_buttons.Count == _hover)
            Fill(graphics, area, theme.Hover);
        _buttons.Add((area, run));
        return area;
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        base.OnMouseMove(e);
        SetHover(ButtonAt(e.Location));
    }

    protected override void OnMouseLeave(EventArgs e)
    {
        base.OnMouseLeave(e);
        SetHover(-1);
    }

    protected override void OnMouseClick(MouseEventArgs e)
    {
        base.OnMouseClick(e);
        if (e.Button == MouseButtons.Left && ButtonAt(e.Location) is var index && index >= 0)
            _buttons[index].Run();
    }

    private int PaintField(Graphics graphics, Theme theme, Rectangle inner, int top, string label, string value, TextFormatFlags ellipsis)
    {
        const TextFormatFlags flags = TextFormatFlags.SingleLine | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.NoPadding;
        int labelWidth = Px(84), height = Px(24);
        TextRenderer.DrawText(graphics, label, Small, new Rectangle(inner.Left, top, labelWidth, height), theme.Dim, flags);
        TextRenderer.DrawText(graphics, value, Small, Rectangle.FromLTRB(inner.Left + labelWidth, top, inner.Right, top + height), theme.Text, flags | ellipsis);
        return top + height;
    }

    private int PaintLine(Graphics graphics, Theme theme, Rectangle card, int top)
    {
        Fill(graphics, new Rectangle(card.Left, top, card.Width, 1), theme.Line);
        return top + Px(9);
    }

    private int ButtonAt(Point location) => _buttons.FindIndex(button => button.Area.Contains(location));

    private void SetHover(int index)
    {
        if (index == _hover)
            return;
        _hover = index;
        Cursor = index >= 0 ? Cursors.Hand : Cursors.Default;
        Invalidate();
    }
}
