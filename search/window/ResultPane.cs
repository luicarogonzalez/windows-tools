namespace QuickSearch;

/// <summary>
/// The list on the left: the best match highlighted and the rest grouped by kind. A click opens the
/// result; the arrow on the right only selects it, to see its details.
/// </summary>
internal sealed class ResultPane : Surface
{
    private const int HeaderHeight = 34, RowHeight = 38, BestHeight = 66, ArrowWidth = 38;

    /// <summary>A line in the list: a group title (without <paramref name="Row"/>) or a result.</summary>
    private readonly record struct Line(string Header, ResultKind? Tab, ResultRow? Row, bool IsBest, int Top, int Height);

    private static readonly (ResultKind Kind, string Title)[] Groups =
    [
        (ResultKind.App, "Apps"), (ResultKind.Folder, "Folders"), (ResultKind.Document, "Documents"),
        (ResultKind.Picture, "Photos"), (ResultKind.Video, "Videos"), (ResultKind.Music, "Music"), (ResultKind.Other, "Other files"),
    ];

    private readonly List<Line> _lines = [];
    private int _contentHeight;
    private int _scroll;
    private int _selected = -1;
    private int _hover = -1;
    private int? _dragOffset; // when dragging the scroll bar

    public event Action? SelectionChanged;
    public event Action? Opened;
    public event Action<Point>? MenuRequested;
    public event Action<ResultKind>? GroupRequested;

    public ResultRow? Selected => _selected >= 0 ? _lines[_selected].Row : null;

    /// <param name="onlyKind">The chosen tab; null for all kinds.</param>
    public void SetResults(SearchOutcome outcome, ResultKind? onlyKind, bool keepSelection)
    {
        string? target = keepSelection ? Selected?.Target : null;
        _lines.Clear();
        _contentHeight = Px(4);

        List<ResultRow> rows = outcome.Rows;
        if (outcome.IsRecent)
        {
            AddGroup("Recent", null, rows);
        }
        else if (onlyKind is { } kind)
        {
            AddGroup($"{Groups.First(g => g.Kind == kind).Title}{Count(kind)}", null, rows);
        }
        else if (rows.Count > 0)
        {
            AddLine(new Line("Best match", null, null, false, 0, HeaderHeight));
            AddLine(new Line("", null, rows[0], true, 0, BestHeight));
            foreach (var (groupKind, title) in Groups)
                AddGroup($"{title}{Count(groupKind)}", groupKind == ResultKind.Other ? null : groupKind, rows.Skip(1).Where(r => r.Kind == groupKind).Take(MaxInGroup(groupKind)));
        }

        _hover = -1;
        _selected = _lines.FindIndex(l => l.Row is not null && l.Row.Target == target);
        if (_selected < 0)
        {
            _selected = _lines.FindIndex(l => l.Row is not null);
            _scroll = 0;
        }
        ScrollTo(_scroll);
        SelectionChanged?.Invoke();

        string Count(ResultKind group) => outcome.Counts[(int)group] is > 0 and int count ? $" ({count:N0})" : "";
    }

    public void MoveSelection(int offset)
    {
        List<int> rows = Enumerable.Range(0, _lines.Count).Where(i => _lines[i].Row is not null).ToList();
        if (rows.Count > 0)
            Select(rows[Math.Clamp(rows.IndexOf(_selected) + offset, 0, rows.Count - 1)]);
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        Theme theme = Theme.Current;
        Fill(e.Graphics, ClientRectangle, theme.Background);

        for (int i = 0; i < _lines.Count; i++)
        {
            Line line = _lines[i];
            Rectangle area = new(0, line.Top - _scroll, Width, line.Height);
            if (area.Bottom < 0 || area.Top > Height)
                continue;
            if (line.Row is null)
                PaintHeader(e.Graphics, theme, line, area, i == _hover);
            else
                PaintRow(e.Graphics, theme, line, line.Row, area, i);
        }

        if (ScrollBarThumb is { IsEmpty: false } thumb)
            Fill(e.Graphics, thumb, theme.Dim);
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        base.OnMouseMove(e);
        if (_dragOffset is { } offset)
        {
            Rectangle thumb = ScrollBarThumb;
            ScrollTo((int)((long)(e.Y - offset) * (_contentHeight - Height) / Math.Max(1, Height - thumb.Height)));
            return;
        }
        SetHover(LineAt(e.Y));
    }

    protected override void OnMouseLeave(EventArgs e)
    {
        base.OnMouseLeave(e);
        SetHover(-1);
    }

    protected override void OnMouseWheel(MouseEventArgs e)
    {
        base.OnMouseWheel(e);
        ScrollTo(_scroll - e.Delta * Px(RowHeight) * 3 / SystemInformation.MouseWheelScrollDelta);
        SetHover(LineAt(e.Y));
    }

    protected override void OnMouseDown(MouseEventArgs e)
    {
        base.OnMouseDown(e);
        Rectangle thumb = ScrollBarThumb;
        if (e.Button == MouseButtons.Left && !thumb.IsEmpty && e.X >= Width - Px(12))
        {
            _dragOffset = thumb.Contains(thumb.X, e.Y) ? e.Y - thumb.Y : thumb.Height / 2;
            OnMouseMove(e);
            return;
        }

        int index = LineAt(e.Y);
        if (index < 0)
            return;
        if (_lines[index].Row is null)
        {
            if (e.Button == MouseButtons.Left && _lines[index].Tab is { } tab)
                GroupRequested?.Invoke(tab);
            return;
        }

        Select(index);
        if (e.Button == MouseButtons.Right)
            MenuRequested?.Invoke(e.Location);
    }

    protected override void OnMouseUp(MouseEventArgs e)
    {
        base.OnMouseUp(e);
        bool dragged = _dragOffset is not null;
        _dragOffset = null;
        if (!dragged && e.Button == MouseButtons.Left && e.X < Width - Px(ArrowWidth) && LineAt(e.Y) is var index && index >= 0 && index == _selected)
            Opened?.Invoke();
    }

    protected override void OnResize(EventArgs e)
    {
        base.OnResize(e);
        ScrollTo(_scroll);
    }

    private void PaintHeader(Graphics graphics, Theme theme, Line line, Rectangle area, bool isHover)
    {
        Color color = isHover && line.Tab is not null ? theme.AccentText : theme.Text;
        TextRenderer.DrawText(graphics, line.Header, Strong, Rectangle.FromLTRB(Px(16), area.Top + Px(4), Width - Px(ArrowWidth), area.Bottom), color, OneLine);
    }

    private void PaintRow(Graphics graphics, Theme theme, Line line, ResultRow row, Rectangle area, int index)
    {
        if (index == _selected)
            Fill(graphics, area, theme.Selection);
        else if (index == _hover)
            Fill(graphics, area, theme.Hover);

        IconSize size = line.IsBest ? IconSize.Large : IconSize.Small;
        int icon = ShellIcons.PixelSize(size);
        int left = Px(16);
        ShellIcons.Draw(graphics, row.Icon, size, left, area.Top + (area.Height - icon) / 2);
        left += icon + Px(12);
        int right = Width - Px(ArrowWidth);

        if (line.IsBest)
        {
            int middle = area.Top + area.Height / 2;
            TextRenderer.DrawText(graphics, row.Name, Strong, Rectangle.FromLTRB(left, middle - Px(22), right, middle), theme.Text, OneLine);
            TextRenderer.DrawText(graphics, row.KindName, Small, Rectangle.FromLTRB(left, middle, right, middle + Px(20)), theme.Dim, OneLine);
        }
        else
        {
            int width = Math.Min(Measure(graphics, row.Name, Normal), right - left);
            TextRenderer.DrawText(graphics, row.Name, Normal, new Rectangle(left, area.Top, width, area.Height), theme.Text, OneLine);
            if (row.ParentName.Length > 0 && left + width + Px(40) < right)
                TextRenderer.DrawText(graphics, $" - in {row.ParentName}", Small, Rectangle.FromLTRB(left + width, area.Top, right, area.Bottom), theme.Dim, OneLine);
        }

        if (index == _selected || index == _hover)
            TextRenderer.DrawText(graphics, "\uE76C", SmallGlyphs, Rectangle.FromLTRB(right, area.Top, Width - Px(10), area.Bottom), theme.Text, OneLine | TextFormatFlags.HorizontalCenter);
    }

    private static int MaxInGroup(ResultKind kind) => kind == ResultKind.Other ? int.MaxValue : 4;

    private void AddGroup(string title, ResultKind? tab, IEnumerable<ResultRow> rows)
    {
        bool isFirst = true;
        foreach (ResultRow row in rows)
        {
            if (isFirst)
                AddLine(new Line(title, tab, null, false, 0, HeaderHeight));
            isFirst = false;
            AddLine(new Line("", null, row, false, 0, RowHeight));
        }
    }

    private void AddLine(Line line)
    {
        line = line with { Top = _contentHeight, Height = Px(line.Height) };
        _lines.Add(line);
        _contentHeight += line.Height;
    }

    private void Select(int index)
    {
        if (index == _selected)
            return;
        _selected = index;

        // Going back to the first result also shows its title.
        Line line = _lines[index];
        int top = index <= 1 ? 0 : line.Top;
        if (top < _scroll)
            ScrollTo(top);
        else if (line.Top + line.Height > _scroll + Height)
            ScrollTo(line.Top + line.Height - Height);
        Invalidate();
        SelectionChanged?.Invoke();
    }

    private void ScrollTo(int position)
    {
        _scroll = Math.Clamp(position, 0, Math.Max(0, _contentHeight - Height));
        Invalidate();
    }

    private Rectangle ScrollBarThumb
    {
        get
        {
            if (_contentHeight <= Height || Height == 0)
                return Rectangle.Empty;
            int height = Math.Max(Px(30), (int)((long)Height * Height / _contentHeight));
            int top = (int)((long)_scroll * (Height - height) / (_contentHeight - Height));
            return new Rectangle(Width - Px(5), top, Px(3), height);
        }
    }

    private int LineAt(int y) => _lines.FindIndex(l => y + _scroll >= l.Top && y + _scroll < l.Top + l.Height);

    private void SetHover(int index)
    {
        if (index == _hover)
            return;
        _hover = index;
        Cursor = index >= 0 && _lines[index].Tab is not null ? Cursors.Hand : Cursors.Default;
        Invalidate();
    }
}
