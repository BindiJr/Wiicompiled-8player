namespace WiiCompiled.Setup.Common;

/// <summary>
/// Who this setup is. The 12-player fork (named "WiiCompiled 8P" until 0.9.7-8p.1) installs side by side with an ordinary WiiCompiled install, so
/// every name another install could share is its own here: the install folder, the per-user data folder
/// (which the runtime names in <c>runtime/include/runtime_config.h</c>, <c>kApplicationDirectoryName</c>),
/// the Add/Remove Programs key and the shortcuts. The folders and the key keep their "WiiCompiled8P" names
/// so an install made under the old name upgrades in place with its settings; only what the user reads
/// (the display name, the shortcuts, the setup's file name) says 12-Player. See docs/8-player/35-installer.md.
/// </summary>
public static class ProductIdentity
{
    public const string DisplayName = "WiiCompiled 12-Player";

    /// <summary>Folder under <c>%LOCALAPPDATA%\Programs</c> a default install goes to.</summary>
    public const string InstallDirectoryName = "WiiCompiled8P";

    /// <summary>
    /// Folder under <c>%LOCALAPPDATA%</c> holding Config.toml, NAND, Cache and Logs. Must equal the
    /// runtime's <c>kApplicationDirectoryName</c>, or setup writes the disc path where the game never looks.
    /// </summary>
    public const string ApplicationDataDirectoryName = "WiiCompiled8P";

    /// <summary>Key name below <c>HKCU\...\CurrentVersion\Uninstall</c>.</summary>
    public const string UninstallKeyName = "WiiCompiled8P";

    public const string ShortcutFileName = "WiiCompiled 12-Player.lnk";

    /// <summary>Shortcut names earlier releases created; setup replaces them and uninstall removes them.</summary>
    public static readonly string[] LegacyShortcutFileNames = ["WiiCompiled 8P.lnk"];

    /// <summary>The GitHub repository whose releases carry this setup (owner/name).</summary>
    public const string ReleasesRepository = "BindiJr/Wiicompiled-8player";

    /// <summary>Where new versions of this setup are published.</summary>
    public const string ReleasesUrl = "https://github.com/" + ReleasesRepository + "/releases";
}
