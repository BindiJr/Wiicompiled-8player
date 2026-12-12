using WiiCompiled.Setup.Common;

namespace WiiCompiled.Setup.Windows;

/// <summary>
/// What a double-click on the setup does. It asks for the player's own disc image and then runs exactly
/// the <c>--silent --game</c> install a caller would, into <see cref="ProductInfo.DefaultInstallDirectory"/>.
/// Everything else (another folder, a portable install, Retro Rewind) stays on the command line.
/// </summary>
internal static class InteractiveInstall
{
    public static int Run()
    {
        Console.Out.WriteLine($"{ProductInfo.Name} setup {ProductInfo.Version}");
        Console.Out.WriteLine("Mario Kart Wii with up to 12 players in split screen.");
        Console.Out.WriteLine();
        Console.Out.WriteLine("This setup contains no game. It builds the game on this PC from your own");
        Console.Out.WriteLine("Mario Kart Wii disc image. The first build takes several minutes.");
        Console.Out.WriteLine();
        var updating = new Installation(ProductInfo.DefaultInstallDirectory).IsPresent;
        var renaming = !updating && LegacyMigration.LegacyDefaultInstallPending;
        Console.Out.WriteLine(renaming
            ? $"Updating the install in {LegacyMigration.LegacyDefaultInstallDirectory}. It moves to " +
              $"{ProductInfo.DefaultInstallDirectory} (the mod's new name). Settings and saves are kept."
            : updating
            ? $"Updating the install in {ProductInfo.DefaultInstallDirectory}. Settings and saves are kept."
            : $"Install folder: {ProductInfo.DefaultInstallDirectory}");
        Console.Out.WriteLine("(An ordinary WiiCompiled install, if you have one, is left alone.)");
        Console.Out.WriteLine();

        var gamePath = RememberedDiscImage() ?? AskForDiscImage();
        if (gamePath is null)
        {
            Console.Out.WriteLine("Nothing was installed.");
            return 1;
        }

        HostCpuRequirement.EnsureSupported(X86CpuProfile.V2);
        using var cancellationSignal = CancellationSignal.ObserveEnvironment();
        var command = CommandLine.Parse(["--silent", "--game", gamePath]);
        int exitCode;
        try
        {
            exitCode = ConsoleCommands.Install(command, cancellationSignal.Token).GetAwaiter().GetResult();
        }
        catch (Exception ex)
        {
            Console.Out.WriteLine();
            Console.Out.WriteLine("Setup failed: " + ex.Message);
            Console.Out.WriteLine("The full log is " + Path.Combine(Path.GetTempPath(), "WiiCompiled12P-setup.log"));
            return 1;
        }

        Console.Out.WriteLine();
        if (exitCode == 0) RememberDiscImage(gamePath);
        if (exitCode == 0)
            Console.Out.WriteLine(
                $"Done. Start the game from the \"{ProductInfo.Name}\" shortcut on your desktop or in the Start menu.");
        else
            Console.Out.WriteLine("Setup did not finish. The full log is " +
                                  Path.Combine(Path.GetTempPath(), "WiiCompiled12P-setup.log"));
        return exitCode;
    }

    /// <summary>The disc image the last successful double-click install used, kept beside Config.toml.
    /// The setup checks the disc again on every update; remembering it saves finding the file.</summary>
    private static string RememberedDiscFile => Path.Combine(
        Path.GetDirectoryName(RuntimeConfiguration.ApplicationDataConfigPath)!, "setup-disc-image.txt");

    /// <summary>The same file under the data folder's old name, read before the install has moved it.</summary>
    private static string LegacyRememberedDiscFile =>
        Path.Combine(LegacyMigration.LegacyDataDirectory, "setup-disc-image.txt");

    private static string? RememberedDiscImage()
    {
        string path;
        try
        {
            var file = File.Exists(RememberedDiscFile) ? RememberedDiscFile : LegacyRememberedDiscFile;
            if (!File.Exists(file)) return null;
            path = File.ReadAllText(file).Trim();
        }
        catch (IOException) { return null; }
        catch (UnauthorizedAccessException) { return null; }
        if (path.Length == 0 || !File.Exists(path)) return null;

        Console.Out.WriteLine("Disc image used last time:");
        Console.Out.WriteLine("  " + path);
        Console.Out.Write("Press Enter to use it, or type N to choose another: ");
        var answer = Console.ReadLine();
        if (answer is null) return null;
        Console.Out.WriteLine();
        return answer.Trim().Length == 0 || answer.Trim().StartsWith('y') || answer.Trim().StartsWith('Y')
            ? path
            : null;
    }

    private static void RememberDiscImage(string path)
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(RememberedDiscFile)!);
            File.WriteAllText(RememberedDiscFile, path);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            // Only a convenience: the next update asks for the disc again.
        }
    }

    private static string? AskForDiscImage()
    {
        for (var attempt = 0; attempt < 5; attempt++)
        {
            Console.Out.WriteLine("Drag your Mario Kart Wii disc image (.iso, .wbfs, .rvz, ...) onto this window,");
            Console.Out.Write("then press Enter: ");
            var line = Console.ReadLine();
            if (line is null) return null;
            var path = line.Trim().Trim('"').Trim();
            if (path.Length == 0) continue;
            if (!File.Exists(path))
            {
                Console.Out.WriteLine($"No file at {path}.");
                Console.Out.WriteLine();
                continue;
            }
            try
            {
                InputValidation.ValidateExtension(path);
            }
            catch (Exception ex)
            {
                Console.Out.WriteLine(ex.Message);
                Console.Out.WriteLine();
                continue;
            }
            return Path.GetFullPath(path);
        }
        return null;
    }
}
