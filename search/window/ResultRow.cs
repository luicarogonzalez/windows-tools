namespace QuickSearch;

/// <summary>A result ready to show. The date and size arrive a moment after the rest.</summary>
internal sealed class ResultRow
{
    public required string Name { get; init; }

    /// <summary>The folder that contains it; empty if it is an application.</summary>
    public required string Folder { get; init; }

    /// <summary>What gets opened: a path or, for almost every application, shell:AppsFolder\…</summary>
    public required string Target { get; init; }
    public required int Icon { get; init; }
    public required ResultKind Kind { get; init; }
    public FileDetails? Details { get; set; }

    /// <summary>Only the folder's name, for the list.</summary>
    public string ParentName => Folder.Length <= 3 ? Folder : Path.GetFileName(Folder);

    public string KindName => Kind switch
    {
        ResultKind.App => "App",
        ResultKind.Folder => "Folder",
        ResultKind.Document => $"{Extension} document",
        ResultKind.Picture => $"{Extension} image",
        ResultKind.Video => $"{Extension} video",
        ResultKind.Music => $"{Extension} audio",
        _ => Extension.Length > 0 ? $"{Extension} file" : "File",
    };

    /// <summary>Programs Windows can run as administrator.</summary>
    public bool CanElevate => Kind == ResultKind.App ? !Target.Contains('!') : Extension is "EXE" or "CMD" or "BAT" or "MSC";

    private string Extension => Path.GetExtension(Name).TrimStart('.').ToUpperInvariant();
}
