using System.Text;

namespace QuickSearch;

/// <summary>
/// Stores names in 1 byte per ASCII letter and 2 or 3 for the rest. It is like UTF-8, but encodes each
/// char separately: NTFS allows names with invalid UTF-16 and UTF-8 would lose them.
/// </summary>
internal static class NameCodec
{
    public const int MaxBytesPerChar = 3;

    public static int Encode(ReadOnlySpan<char> name, Span<byte> destination)
    {
        int written = 0;
        while (true)
        {
            Ascii.FromUtf16(name, destination[written..], out int ascii);
            written += ascii;
            if (ascii == name.Length)
                return written;

            char c = name[ascii];
            if (c < 0x800)
            {
                destination[written++] = (byte)(0xC0 | (c >> 6));
            }
            else
            {
                destination[written++] = (byte)(0xE0 | (c >> 12));
                destination[written++] = (byte)(0x80 | ((c >> 6) & 0x3F));
            }
            destination[written++] = (byte)(0x80 | (c & 0x3F));
            name = name[(ascii + 1)..];
        }
    }

    /// <summary>The destination must have at least as many chars as the source has bytes.</summary>
    public static int Decode(ReadOnlySpan<byte> source, Span<char> destination, bool ignoreAccents)
    {
        int written = 0;
        while (true)
        {
            Ascii.ToUtf16(source, destination[written..], out int ascii);
            written += ascii;
            if (ascii == source.Length)
                return written;

            source = source[ascii..];
            if (source[0] < 0xE0)
            {
                char c = (char)(((source[0] & 0x1F) << 6) | (source[1] & 0x3F));
                destination[written++] = ignoreAccents ? Accents.Remove(c) : c;
                source = source[2..];
            }
            else
            {
                destination[written++] = (char)(((source[0] & 0x0F) << 12) | ((source[1] & 0x3F) << 6) | (source[2] & 0x3F));
                source = source[3..];
            }
        }
    }
}
