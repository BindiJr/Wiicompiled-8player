namespace WiiCompiled.Setup.Common;

/// <summary>
/// Where setup finds the account's folders and its uninstall entries. Normally the real ones. With
/// <see cref="Variable"/> set to a folder, an ordinary install, its data folder, its shortcuts and its
/// uninstall entry all land under that folder (and under a registry key of their own) instead, so an
/// install, upgrade or migration can be tried on a PC without touching the installation that PC really
/// has. Only setup honors it: a game started from such an install still uses the account's real data
/// folder, so a sandbox install is for testing setup, not for playing.
/// </summary>
public static class SetupSandbox
{
    public const string Variable = "WIICOMPILED_SETUP_SANDBOX";

    public static string? Root
    {
        get
        {
            var value = Environment.GetEnvironmentVariable(Variable);
            return string.IsNullOrWhiteSpace(value) ? null : Path.GetFullPath(value);
        }
    }

    public static string LocalApplicationData => Root is { } root
        ? Directory.CreateDirectory(Path.Combine(root, "LocalAppData")).FullName
        : Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);

    public static string Desktop => Root is { } root
        ? Directory.CreateDirectory(Path.Combine(root, "Desktop")).FullName
        : Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory);

    public static string StartMenuPrograms => Root is { } root
        ? Directory.CreateDirectory(Path.Combine(root, "StartMenu", "Programs")).FullName
        : Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.StartMenu), "Programs");

    /// <summary>The HKCU key the product's uninstall entries sit under, with a trailing backslash.</summary>
    public static string UninstallRegistryRoot => Root is null
        ? @"Software\Microsoft\Windows\CurrentVersion\Uninstall\"
        : @"Software\WiiCompiledSetupSandbox\Uninstall\";
}
