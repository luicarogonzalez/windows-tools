namespace QuickSearch;

/// <summary>Kind of result, to group them. The service returns all of them except applications.</summary>
internal enum ResultKind : byte { App, Document, Folder, Picture, Video, Music, Other }

internal static class ResultKinds
{
    public const int Count = 7;

    private static readonly Dictionary<string, ResultKind>.AlternateLookup<ReadOnlySpan<char>> ByExtension = BuildTable();

    public static ResultKind Of(ReadOnlySpan<char> name, bool isFolder)
    {
        if (isFolder)
            return ResultKind.Folder;
        int dot = name.LastIndexOf('.');
        return dot >= 0 && ByExtension.TryGetValue(name[(dot + 1)..], out ResultKind kind) ? kind : ResultKind.Other;
    }

    private static Dictionary<string, ResultKind>.AlternateLookup<ReadOnlySpan<char>> BuildTable()
    {
        Dictionary<string, ResultKind> table = new(StringComparer.OrdinalIgnoreCase);
        Add(ResultKind.Document, "pdf doc docx docm dot dotx odt rtf txt md xls xlsx xlsm xlsb ods csv ppt pptx pps ppsx odp epub vsdx");
        Add(ResultKind.Picture, "jpg jpeg jfif png gif bmp webp svg tif tiff heic heif avif psd raw cr2 nef dng");
        Add(ResultKind.Video, "mp4 mkv avi mov wmv webm m4v flv mpg mpeg 3gp");
        Add(ResultKind.Music, "mp3 wav flac m4a ogg opus aac wma mid");
        return table.GetAlternateLookup<ReadOnlySpan<char>>();

        void Add(ResultKind kind, string extensions)
        {
            foreach (string extension in extensions.Split(' '))
                table[extension] = kind;
        }
    }
}
