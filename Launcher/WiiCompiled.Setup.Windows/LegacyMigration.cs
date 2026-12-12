using Microsoft.Win32;
using WiiCompiled.Setup.Common;

namespace WiiCompiled.Setup.Windows;

/// <summary>
/// Until 0.9.7-8p.1 this product was "WiiCompiled 8P" and its folders and uninstall key said so. The first
/// ordinary (non-portable) install by a setup that knows the new names moves what it finds under the old
/// ones: the default install folder, the per-user data folder (Config.toml, NAND, saves, logs,
/// screenshots), the uninstall entry and the shortcuts. Nothing is merged: a folder is moved only when the
/// old one exists and the new one does not. The game makes the same data-folder move at startup
/// (runtime_config.h, MigrateLegacyApplicationData). Portable installations keep their own UserData and
/// are never touched.
/// </summary>
internal static class LegacyMigration
{
    private static string LocalAppData =>
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);

    public static string LegacyDefaultInstallDirectory =>
        Path.Combine(LocalAppData, "Programs", ProductIdentity.LegacyInstallDirectoryName);

    public static string DataDirectory =>
        Path.Combine(LocalAppData, ProductIdentity.ApplicationDataDirectoryName);

    public static string LegacyDataDirectory =>
        Path.Combine(LocalAppData, ProductIdentity.LegacyApplicationDataDirectoryName);

    private const string LegacyUninstallKey =
        @"Software\Microsoft\Windows\CurrentVersion\Uninstall\" + ProductIdentity.LegacyUninstallKeyName;

    /// <summary>Whether an install under the old default folder would be moved by a default install.</summary>
    public static bool LegacyDefaultInstallPending =>
        !Directory.Exists(ProductInfo.DefaultInstallDirectory) &&
        new Installation(LegacyDefaultInstallDirectory).IsPresent;

    /// <summary>
    /// Moves <paramref name="legacy"/> to <paramref name="current"/> when only the old one exists.
    /// Returns whether it moved. A folder in use fails as a whole (a rename on one volume), with a
    /// message that says what to do.
    /// </summary>
    internal static bool MoveIfOnlyLegacyExists(string legacy, string current, string what, Action<string> log)
    {
        if (!Directory.Exists(legacy)) return false;
        if (Directory.Exists(current) || File.Exists(current))
        {
            log($"Both {legacy} and {current} exist; {what} was left where it is and {current} is used.");
            return false;
        }
        try
        {
            Directory.Move(legacy, current);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw new InvalidOperationException(
                $"Setup could not move {what} from {legacy} to {current}. Close the game and any window " +
                "showing that folder, then run setup again. (" + ex.Message + ")", ex);
        }
        log($"Moved {what} from {legacy} to {current}.");
        return true;
    }

    /// <summary>Moves the per-user data folder to its new name. Returns whether it moved.</summary>
    public static bool MigrateDataDirectory(Action<string> log) =>
        MoveIfOnlyLegacyExists(LegacyDataDirectory, DataDirectory, "your settings and saves", log);

    /// <summary>
    /// Undoes <see cref="MigrateDataDirectory"/> after an install that did not finish: the game still
    /// installed is the old one and looks for its data under the old name. Best effort.
    /// </summary>
    public static void RollBackDataDirectory(string installDirectory, Action<string> log)
    {
        try
        {
            if (Directory.Exists(LegacyDataDirectory) || !Directory.Exists(DataDirectory)) return;
            Directory.Move(DataDirectory, LegacyDataDirectory);
            // The old game reads the disc files through this path, and its install folder may have moved.
            var config = Path.Combine(LegacyDataDirectory, RuntimeConfiguration.ConfigFileName);
            var assets = Path.Combine(installDirectory, "GameAssets", "DATA");
            if (File.Exists(config) && Directory.Exists(assets)) RuntimeConfiguration.SetDvdRoot(config, assets);
            log($"Setup did not finish: moved your settings and saves back to {LegacyDataDirectory}.");
        }
        catch (Exception ex)
        {
            log($"Could not move {DataDirectory} back to {LegacyDataDirectory}: {ex.Message}");
        }
    }

    /// <summary>
    /// Moves an installation from <paramref name="legacyDirectory"/> to <paramref name="installDirectory"/>
    /// and reconciles its recorded location. Returns the moved installation's state, or null when there
    /// was nothing to move.
    /// </summary>
    internal static InstallState? MoveInstallation(string legacyDirectory, string installDirectory,
        IInstallReporter reporter)
    {
        if (!new Installation(legacyDirectory).IsPresent) return null;
        if (!MoveIfOnlyLegacyExists(legacyDirectory, installDirectory, "the installation", reporter.Diagnostic))
            return null;
        var moved = new Installation(installDirectory);
        PortableInstallHealing.HealRelocatedInstall(moved, reporter);
        return moved.ReadInstallState();
    }

    /// <summary>
    /// For an install into the default folder: brings an installation under the old default folder
    /// along, with its uninstall entry and shortcuts. Returns whether an installation was moved.
    /// </summary>
    public static bool MigrateDefaultInstall(string installDirectory, IInstallReporter reporter)
    {
        if (!FileSystemUtilities.NormalizePath(installDirectory).Equals(
                FileSystemUtilities.NormalizePath(ProductInfo.DefaultInstallDirectory),
                StringComparison.OrdinalIgnoreCase))
            return false;
        var legacy = LegacyDefaultInstallDirectory;
        var state = MoveInstallation(legacy, installDirectory, reporter);
        if (state is null) return false;
        try
        {
            ShellIntegration.RegisterUninstaller(installDirectory, state.RetroRewindInstalled);
            RemoveLegacyUninstallEntry(legacy);
            ShellIntegration.ReplaceLegacyShortcuts(installDirectory);
        }
        catch (Exception ex)
        {
            reporter.Diagnostic("The installation was moved, but its Windows entries were not updated: " +
                                ex.Message);
        }
        return true;
    }

    /// <summary>
    /// Removes the old-name uninstall entry when it describes the installation that was at
    /// <paramref name="legacyDirectory"/> (or one that no longer exists), so Apps &amp; Features shows one.
    /// </summary>
    internal static void RemoveLegacyUninstallEntry(string legacyDirectory)
    {
        using (var key = Registry.CurrentUser.OpenSubKey(LegacyUninstallKey))
        {
            if (key is null) return;
            var location = key.GetValue("InstallLocation") as string;
            if (!string.IsNullOrWhiteSpace(location) && Directory.Exists(location) &&
                !location.TrimEnd('\\').Equals(legacyDirectory.TrimEnd('\\'), StringComparison.OrdinalIgnoreCase))
                return;
        }
        Registry.CurrentUser.DeleteSubKeyTree(LegacyUninstallKey, throwOnMissingSubKey: false);
    }
}
