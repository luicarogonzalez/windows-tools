namespace QuickSearch;

/// <summary>Removes accents and diaereses from Latin letters, without changing the length of the text.</summary>
internal static class Accents
{
    private const char First = 'À', Last = 'ÿ';
    private const string With = "ÀÁÂÃÄÅàáâãäåÈÉÊËèéêëÌÍÎÏìíîïÒÓÔÕÖòóôõöÙÚÛÜùúûüÑñÇçÝýÿ";
    private const string Without = "AAAAAAaaaaaaEEEEeeeeIIIIiiiiOOOOOoooooUUUUuuuuNnCcYyy";

    private static readonly char[] Table = BuildTable();

    public static char Remove(char c) => c is >= First and <= Last ? Table[c - First] : c;

    public static string Remove(string text) => string.Create(text.Length, text, (target, source) =>
    {
        for (int i = 0; i < target.Length; i++)
            target[i] = Remove(source[i]);
    });

    private static char[] BuildTable()
    {
        char[] table = new char[Last - First + 1];
        for (int i = 0; i < table.Length; i++)
        {
            char c = (char)(First + i);
            int at = With.IndexOf(c);
            table[i] = at >= 0 ? Without[at] : c;
        }
        return table;
    }
}
