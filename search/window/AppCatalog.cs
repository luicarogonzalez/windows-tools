using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;

namespace QuickSearch;

/// <summary>The applications in the Start menu, including Store apps, which have no file to open.</summary>
internal sealed class AppCatalog
{
    public const string LaunchPrefix = @"shell:AppsFolder\";

    /// <param name="SearchName">The name without accents, for when the search has none either.</param>
    /// <param name="PackageName">A Store app's original name, almost always in English; empty for the rest.</param>
    private readonly record struct App(string Name, string SearchName, string PackageName, string LaunchName);

    /// <summary>Brands many packages start with: searching for them must not bring up all of those applications.</summary>
    private static readonly string[] Brands = ["Microsoft", "Windows"];

    private List<App> _apps = [];

    public List<(string Name, string LaunchName, int Score)> Search(NameQuery query) =>
        _apps.Select(app => (App: app, Score: Score(app, query)))
            .Where(match => match.Score >= 0)
            .OrderBy(match => match.Score)
            .Select(match => (match.App.Name, match.App.LaunchName, match.Score))
            .ToList();

    /// <summary>A localized "Notas rápidas" is also found as "sticky notes": the name that matches best counts.</summary>
    private static int Score(App app, NameQuery query)
    {
        int byName = query.Score(query.IgnoreAccents ? app.SearchName : app.Name);
        int byPackage = app.PackageName.Length > 0 ? query.Score(app.PackageName) : -1;
        return byName < 0 || byPackage < 0 ? Math.Max(byName, byPackage) : Math.Min(byName, byPackage);
    }

    /// <summary>Must be called from an STA thread.</summary>
    public void Load()
    {
        List<App> apps = [];
        object shell = Activator.CreateInstance(Type.GetTypeFromProgID("Shell.Application", throwOnError: true)!)!;
        object folder = Invoke(shell, "NameSpace", "shell:AppsFolder")!;
        object items = Invoke(folder, "Items")!;
        int count = (int)Get(items, "Count")!;
        for (int i = 0; i < count; i++)
        {
            if (Invoke(items, "Item", i) is not { } item)
                continue;
            string name = (string)Get(item, "Name")!;
            string id = (string)Get(item, "Path")!;
            apps.Add(new App(name, Accents.Remove(name), PackageName(id), LaunchPrefix + id));
            Marshal.FinalReleaseComObject(item);
        }
        foreach (object com in new[] { items, folder, shell })
            Marshal.FinalReleaseComObject(com);
        _apps = apps;
    }

    /// <summary>Gets "Sticky Notes" out of "Microsoft.MicrosoftStickyNotes_8wekyb3d8bbwe!App".</summary>
    private static string PackageName(string id)
    {
        // Only Store apps have the form Publisher.Name_publisher!application.
        int end = id.IndexOf('!') is > 0 and int mark ? id.LastIndexOf('_', mark) : -1;
        if (end < 0)
            return "";

        ReadOnlySpan<char> name = id.AsSpan(0, end);
        name = name[(name.IndexOf('.') + 1)..];
        foreach (string brand in Brands)
        {
            if (name.StartsWith(brand, StringComparison.Ordinal))
                name = name[brand.Length..].TrimStart('.');
        }

        StringBuilder words = new(name.Length + 4);
        for (int i = 0; i < name.Length; i++)
        {
            bool startsWord = i > 0 && char.IsUpper(name[i])
                && (char.IsLower(name[i - 1]) || (char.IsUpper(name[i - 1]) && i + 1 < name.Length && char.IsLower(name[i + 1])));
            if (startsWord)
                words.Append(' ');
            words.Append(name[i] == '.' ? ' ' : name[i]);
        }
        return words.ToString();
    }

    private static object? Invoke(object target, string method, params object[] arguments) =>
        target.GetType().InvokeMember(method, BindingFlags.InvokeMethod, null, target, arguments);

    private static object? Get(object target, string property) =>
        target.GetType().InvokeMember(property, BindingFlags.GetProperty, null, target, null);
}
