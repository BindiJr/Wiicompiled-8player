using Microsoft.Win32;
using WiiCompiled.Setup.Common;

namespace WiiCompiled.Setup.Windows;

internal static class ShellIntegration
{
    private const string ShortcutFileName = ProductIdentity.ShortcutFileName;

    public static void RegisterUninstaller(string installDirectory, bool retroInstalled)
    {
        using var key = Registry.CurrentUser.CreateSubKey(ProductInfo.UninstallKey, writable: true)
                        ?? throw new InvalidOperationException("Could not register the uninstaller.");
        var cli = Path.Combine(installDirectory, ProductInfo.SetupCopyName);
        key.SetValue("DisplayName", ProductInfo.Name);
        key.SetValue("DisplayVersion", ProductInfo.Version);
        key.SetValue("Publisher", ProductInfo.Name);
        key.SetValue("URLInfoAbout", ProductIdentity.ReleasesUrl);
        key.SetValue("InstallLocation", installDirectory);
        key.SetValue("DisplayIcon", cli);
        key.SetValue("UninstallString", $"\"{cli}\" --uninstall --install-dir \"{installDirectory}\"");
        key.SetValue("QuietUninstallString", $"\"{cli}\" --silent-uninstall --install-dir \"{installDirectory}\"");
        key.SetValue("NoModify", 1, RegistryValueKind.DWord);
        key.SetValue("NoRepair", 1, RegistryValueKind.DWord);
        key.SetValue("EstimatedSize", EstimateSizeKb(installDirectory), RegistryValueKind.DWord);
        key.SetValue("Comments", retroInstalled ? "Includes the Retro Rewind profile" : "12-player split-screen Mario Kart Wii");
    }

    public static void UnregisterUninstaller() =>
        Registry.CurrentUser.DeleteSubKeyTree(ProductInfo.UninstallKey, throwOnMissingSubKey: false);

    /// <summary>
    /// Creates the desktop and Start Menu shortcuts that launch the base game, and removes the ones an
    /// earlier release left there under its old name.
    /// </summary>
    public static void CreateShortcuts(string installDirectory)
    {
        var folders = ShortcutFolders();
        foreach (var folder in folders)
            WriteShortcut(Path.Combine(folder, ShortcutFileName), installDirectory);
        RemoveShortcuts(LegacyShortcutPaths(folders));
    }

    /// <summary>
    /// An upgrade creates no shortcuts (the user may have deleted them), but one that still carries an
    /// earlier release's name is replaced where it stands by one with today's name.
    /// </summary>
    public static void ReplaceLegacyShortcuts(string installDirectory) =>
        ReplaceLegacyShortcuts(ShortcutFolders(), path => WriteShortcut(path, installDirectory));

    internal static void ReplaceLegacyShortcuts(IReadOnlyList<string> folders, Action<string> writeShortcut)
    {
        foreach (var folder in folders)
        {
            var legacy = LegacyShortcutPaths([folder]).Where(File.Exists).ToArray();
            if (legacy.Length == 0) continue;
            writeShortcut(Path.Combine(folder, ShortcutFileName));
            RemoveShortcuts(legacy);
        }
    }

    private static void WriteShortcut(string path, string installDirectory)
    {
        var cli = Path.Combine(installDirectory, ProductInfo.SetupCopyName);
        var shellType = Type.GetTypeFromProgID("WScript.Shell")
                        ?? throw new InvalidOperationException("The Windows Script Host shell is unavailable.");
        dynamic shell = Activator.CreateInstance(shellType)!;
        dynamic shortcut = shell.CreateShortcut(path);
        shortcut.TargetPath = cli;
        shortcut.Arguments = "--launch-base";
        shortcut.WorkingDirectory = installDirectory;
        shortcut.IconLocation = cli + ",0";
        shortcut.Description = "Play Mario Kart Wii with up to 12 players (" + ProductInfo.Name + ")";
        shortcut.Save();
    }

    public static void RemoveShortcuts()
    {
        var folders = ShortcutFolders();
        RemoveShortcuts(folders.Select(folder => Path.Combine(folder, ShortcutFileName))
            .Concat(LegacyShortcutPaths(folders)));
    }

    internal static void RemoveShortcuts(IEnumerable<string> shortcutPaths)
    {
        var failures = new List<Exception>();
        foreach (var path in shortcutPaths)
            DeleteFileBestEffort(path, failures);

        if (failures.Count != 0)
            throw new AggregateException("One or more WiiCompiled shortcuts could not be removed.", failures);
    }

    private static string[] ShortcutFolders() =>
    [
        Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.StartMenu), "Programs"),
    ];

    private static IEnumerable<string> LegacyShortcutPaths(IReadOnlyList<string> folders) =>
        folders.SelectMany(folder => ProductIdentity.LegacyShortcutFileNames.Select(name => Path.Combine(folder, name)));

    private static void DeleteFileBestEffort(string path, List<Exception> failures)
    {
        try
        {
            File.Delete(path);
        }
        catch (Exception ex)
        {
            failures.Add(new IOException($"Could not delete shortcut {path}: {ex.Message}", ex));
        }
    }

    private static int EstimateSizeKb(string directory)
    {
        try
        {
            var bytes = Directory.EnumerateFiles(directory, "*", SearchOption.AllDirectories)
                .Sum(path => new FileInfo(path).Length);
            return (int)Math.Min(int.MaxValue, (bytes + 1023) / 1024);
        }
        catch
        {
            return 0;
        }
    }
}
