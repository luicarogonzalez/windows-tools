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
    /// <param name="LaunchName">shell:AppsFolder\… or, if Windows does not list it, the path of its shortcut.</param>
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

    /// <summary>
    /// Must be called from an STA thread. Only Explorer keeps the list of Windows up to date, and only while it is
    /// the desktop. With Taskbar in its place, that list still has what was removed and lacks what was installed
    /// since then, so it is corrected with the shortcuts in the Start menu.
    /// </summary>
    public void Load()
    {
        List<App> apps = [];
        HashSet<string> names = new(StringComparer.OrdinalIgnoreCase);
        HashSet<string> programs = new(StringComparer.OrdinalIgnoreCase); // identifiers and command lines
        object shell = Activator.CreateInstance(Type.GetTypeFromProgID("Shell.Application", throwOnError: true)!)!;
        object folder = Invoke(shell, "NameSpace", "shell:AppsFolder")!;
        object items = Invoke(folder, "Items")!;
        int count = (int)Get(items, "Count")!;
        for (int i = 0; i < count; i++)
        {
            if (Invoke(items, "Item", i) is not { } item)
                continue;
            string name = WithoutExtension((string)Get(item, "Name")!);
            string id = (string)Get(item, "Path")!;
            bool isStoreApp = id.Contains('!');
            string program = isStoreApp ? "" : Property(item, "System.Link.TargetParsingPath");
            if (!IsGone(program))
            {
                apps.Add(new App(name, Accents.Remove(name), PackageName(id), LaunchPrefix + id));
                names.Add(name);
                programs.Add(id);
                if (program.Length > 0)
                    programs.Add(CommandLine(item, program));
            }
            Marshal.FinalReleaseComObject(item);
        }
        AddMissing(shell, apps, names, programs);
        foreach (object com in new[] { items, folder, shell })
            Marshal.FinalReleaseComObject(com);
        _apps = apps;
    }

    /// <summary>Adds the shortcuts in the Start menu that the list of Windows does not have.</summary>
    private static void AddMissing(object shell, List<App> apps, HashSet<string> names, HashSet<string> programs)
    {
        EnumerationOptions everything = new() { RecurseSubdirectories = true };
        foreach (var root in new[] { Environment.SpecialFolder.StartMenu, Environment.SpecialFolder.CommonStartMenu })
        {
            foreach (string path in Directory.EnumerateFiles(Environment.GetFolderPath(root), "*", everything))
            {
                bool isAddress = path.EndsWith(".url", StringComparison.OrdinalIgnoreCase); // such as Steam games
                if (!isAddress && !path.EndsWith(".lnk", StringComparison.OrdinalIgnoreCase))
                    continue;
                string name = Path.GetFileNameWithoutExtension(path);
                if (names.Contains(name) || (!isAddress && !IsNewProgram(shell, path, programs)))
                    continue;
                names.Add(name);
                apps.Add(new App(name, Accents.Remove(name), "", path));
            }
        }
    }

    /// <summary>The name is not enough: Windows shows some of its own shortcuts with a translated one.</summary>
    private static bool IsNewProgram(object shell, string shortcut, HashSet<string> programs)
    {
        if (Invoke(shell, "NameSpace", Path.GetDirectoryName(shortcut)!) is not { } folder)
            return false;
        object? item = Invoke(folder, "ParseName", Path.GetFileName(shortcut));
        bool isNew = false;
        if (item is not null)
        {
            string program = Property(item, "System.Link.TargetParsingPath");
            isNew = Path.IsPathFullyQualified(program)
                && !programs.Contains(Property(item, "System.AppUserModel.ID"))
                && programs.Add(CommandLine(item, program));
            Marshal.FinalReleaseComObject(item);
        }
        Marshal.FinalReleaseComObject(folder);
        return isNew;
    }

    private static string CommandLine(object item, string program) => $"{program}\n{Property(item, "System.Link.Arguments")}";

    /// <summary>Only on drives with a letter: asking about a network folder that is not there can take long.</summary>
    private static bool IsGone(string program) =>
        program.Length > 2 && program[1] == ':' && Path.IsPathFullyQualified(program) && !Path.Exists(program);

    /// <summary>With file extensions visible, Windows also shows them in the names of web addresses.</summary>
    private static string WithoutExtension(string name) =>
        name.EndsWith(".url", StringComparison.OrdinalIgnoreCase) ? name[..^4] : name;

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

    private static string Property(object item, string name) => Invoke(item, "ExtendedProperty", name) as string ?? "";

    private static object? Get(object target, string property) =>
        target.GetType().InvokeMember(property, BindingFlags.GetProperty, null, target, null);
}
