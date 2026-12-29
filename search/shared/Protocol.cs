using System.Buffers.Binary;

namespace QuickSearch;

/// <param name="Reload">Read the disks in full again.</param>
/// <param name="Kind">Return only results of this kind.</param>
/// <param name="Folder">NTFS record of the folder to search in, if <paramref name="Drive"/> is not '\0'.</param>
internal sealed record SearchRequest(string Query, bool Reload, char Drive = '\0', uint Folder = 0, ResultKind? Kind = null);

internal sealed record FoundItem(string Path, int Score, ResultKind Kind);

/// <param name="Loading">Some disks are still being read: it is worth repeating the search in a moment.</param>
/// <param name="Counts">Total number of results of each kind.</param>
/// <param name="Items">The best of each kind, sorted by score.</param>
internal sealed record SearchResponse(int[] Counts, bool Loading, string Problem, List<FoundItem> Items);

/// <summary>Messages between the window and the service: a 4-byte length and then the content.</summary>
internal static class Protocol
{
    public const string PipeName = "QuickSearchIndex";
    public const int MaxQueryLength = 256;

    private const byte AnyKind = 255;
    private const int MaxRequestBytes = 4096;
    private const int MaxResponseBytes = 16 << 20;

    public static Task WriteAsync(Stream stream, SearchRequest request, CancellationToken cancel) => SendAsync(stream, writer =>
    {
        writer.Write(request.Query);
        writer.Write(request.Reload);
        writer.Write((ushort)request.Drive);
        writer.Write(request.Folder);
        writer.Write((byte?)request.Kind ?? AnyKind);
    }, cancel);

    public static async Task<SearchRequest> ReadRequestAsync(Stream stream, CancellationToken cancel)
    {
        using BinaryReader reader = await ReceiveAsync(stream, MaxRequestBytes, cancel);
        string query = reader.ReadString();
        if (query.Length > MaxQueryLength)
            throw new InvalidDataException("Search text too long");
        bool reload = reader.ReadBoolean();
        char drive = (char)reader.ReadUInt16();
        uint folder = reader.ReadUInt32();
        byte kind = reader.ReadByte();
        return new SearchRequest(query, reload, drive, folder, kind == AnyKind ? null : (ResultKind)kind);
    }

    public static Task WriteAsync(Stream stream, SearchResponse response, CancellationToken cancel) => SendAsync(stream, writer =>
    {
        foreach (int count in response.Counts)
            writer.Write(count);
        writer.Write(response.Loading);
        writer.Write(response.Problem);
        writer.Write(response.Items.Count);
        foreach (FoundItem item in response.Items)
        {
            writer.Write((byte)item.Kind);
            writer.Write(item.Score);
            // As char and not as string: it preserves names with invalid UTF-16, which NTFS allows.
            writer.Write(item.Path.Length);
            foreach (char c in item.Path)
                writer.Write((ushort)c);
        }
    }, cancel);

    public static async Task<SearchResponse> ReadResponseAsync(Stream stream, CancellationToken cancel)
    {
        using BinaryReader reader = await ReceiveAsync(stream, MaxResponseBytes, cancel);
        int[] counts = new int[ResultKinds.Count];
        for (int i = 0; i < counts.Length; i++)
            counts[i] = reader.ReadInt32();
        bool loading = reader.ReadBoolean();
        string problem = reader.ReadString();
        int count = reader.ReadInt32();
        List<FoundItem> items = [];
        for (int i = 0; i < count; i++)
        {
            ResultKind kind = (ResultKind)reader.ReadByte();
            int score = reader.ReadInt32();
            char[] path = new char[reader.ReadInt32()];
            for (int j = 0; j < path.Length; j++)
                path[j] = (char)reader.ReadUInt16();
            items.Add(new FoundItem(new string(path), score, kind));
        }
        return new SearchResponse(counts, loading, problem, items);
    }

    private static async Task SendAsync(Stream stream, Action<BinaryWriter> write, CancellationToken cancel)
    {
        MemoryStream message = new();
        using BinaryWriter writer = new(message);
        writer.Write(0);
        write(writer);
        writer.Flush();
        BinaryPrimitives.WriteInt32LittleEndian(message.GetBuffer(), (int)message.Length - sizeof(int));
        await stream.WriteAsync(message.GetBuffer().AsMemory(0, (int)message.Length), cancel);
        await stream.FlushAsync(cancel);
    }

    private static async Task<BinaryReader> ReceiveAsync(Stream stream, int maxBytes, CancellationToken cancel)
    {
        byte[] header = new byte[sizeof(int)];
        await stream.ReadExactlyAsync(header, cancel);
        int length = BinaryPrimitives.ReadInt32LittleEndian(header);
        if (length < 0 || length > maxBytes)
            throw new InvalidDataException("Invalid message size");

        byte[] body = new byte[length];
        await stream.ReadExactlyAsync(body, cancel);
        return new BinaryReader(new MemoryStream(body));
    }
}
