namespace QuickSearch;

/// <summary>The tabs at the top, which limit the results to one kind, and the status of the search.</summary>
internal sealed class TabStrip : Surface
{
    private static readonly (string Text, ResultKind? Kind)[] Tabs =
    [
        ("All", null), ("Apps", ResultKind.App), ("Documents", ResultKind.Document), ("Folders", ResultKind.Folder),
        ("Photos", ResultKind.Picture), ("Videos", ResultKind.Video), ("Music", ResultKind.Music),
    ];

    private readonly Rectangle[] _areas = new Rectangle[Tabs.Length];
    private int _selected;
    private int _hover = -1;
    private string _status = "";

    public event Action? SelectionChanged;

    public ResultKind? Selected => Tabs[_selected].Kind;

    public void SetStatus(string text)
    {
        _status = text;
        Invalidate();
    }

    public void Select(ResultKind? kind) => SelectAt(Array.FindIndex(Tabs, t => t.Kind == kind));

    public void SelectNext(int offset) => SelectAt((_selected + offset + Tabs.Length) % Tabs.Length);

    private void SelectAt(int index)
    {
        if (index < 0 || index == _selected)
            return;
        _selected = index;
        Invalidate();
        SelectionChanged?.Invoke();
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        Theme theme = Theme.Current;
        Fill(e.Graphics, ClientRectangle, theme.Background);

        int left = Px(16);
        for (int i = 0; i < Tabs.Length; i++)
        {
            Font font = i == _selected ? Strong : Normal;
            int width = Measure(e.Graphics, Tabs[i].Text, font);
            _areas[i] = new Rectangle(left - Px(9), 0, width + Px(18), Height);
            TextRenderer.DrawText(e.Graphics, Tabs[i].Text, font, new Rectangle(left, 0, width + Px(4), Height),
                i == _selected || i == _hover ? theme.Text : theme.Dim, OneLine);
            if (i == _selected)
                Fill(e.Graphics, new Rectangle(left, Height - Px(8), width, Px(3)), theme.Accent);
            left += width + Px(22);
        }

        TextRenderer.DrawText(e.Graphics, _status, Small, new Rectangle(left, 0, Math.Max(0, Width - left - Px(16)), Height), theme.Dim, OneLine | TextFormatFlags.Right);
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        base.OnMouseMove(e);
        SetHover(Array.FindIndex(_areas, a => a.Contains(e.Location)));
    }

    protected override void OnMouseLeave(EventArgs e)
    {
        base.OnMouseLeave(e);
        SetHover(-1);
    }

    protected override void OnMouseDown(MouseEventArgs e)
    {
        base.OnMouseDown(e);
        if (e.Button == MouseButtons.Left)
            SelectAt(Array.FindIndex(_areas, a => a.Contains(e.Location)));
    }

    private void SetHover(int index)
    {
        if (index == _hover)
            return;
        _hover = index;
        Invalidate();
    }
}
