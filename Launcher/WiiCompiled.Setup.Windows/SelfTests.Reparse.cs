using System.Diagnostics;
using WiiCompiled.Setup.Common;

namespace WiiCompiled.Setup.Windows;

// Real NTFS junctions against the shared copy / delete helpers (docs/8-player/80-independent-audit-notes.md,
// findings 1-2): a link inside a tree must never let an operation reach outside it, a link cycle must not hang,
// and a portable move whose cleanup fails must be retried on the next launch rather than recorded as healed.
internal static partial class SelfTests
{
    private static void CreateJunction(string link, string target)
    {
        var start = new ProcessStartInfo("cmd.exe", $"/c mklink /J \"{link}\" \"{target}\"")
        {
            UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardOutput = true, RedirectStandardError = true
        };
        using var process = Process.Start(start) ?? throw new Exception("cmd.exe did not start.");
        process.StandardOutput.ReadToEnd();
        var error = process.StandardError.ReadToEnd();
        process.WaitForExit();
        if (process.ExitCode != 0 || !Directory.Exists(link))
            throw new Exception($"Could not create the junction {link} -> {target}: {error.Trim()}");
    }

    // Removes junctions (the link only, never what they point at) before the scratch tree is deleted.
    private static void RemoveJunctions(string root)
    {
        if (!Directory.Exists(root)) return;
        var pending = new Stack<DirectoryInfo>();
        pending.Push(new DirectoryInfo(root));
        while (pending.Count > 0)
        {
            foreach (var child in pending.Pop().EnumerateDirectories())
            {
                if (child.Attributes.HasFlag(FileAttributes.ReparsePoint)) child.Delete();
                else pending.Push(child);
            }
        }
    }

    private static void ExpectRefused(string what, Action action)
    {
        try { action(); }
        catch (Exception ex) when (ex is IOException or InvalidDataException or InvalidOperationException
                                       or UnauthorizedAccessException) { return; }
        throw new Exception(what + " went through a junction instead of refusing.");
    }

    private static void ExpectSentinel(string sentinel)
    {
        if (!File.Exists(sentinel) || File.ReadAllText(sentinel) != "keep me")
            throw new Exception("The folder outside the tree was changed through a junction.");
        if (Directory.GetFileSystemEntries(Path.GetDirectoryName(sentinel)!).Length != 1)
            throw new Exception("Something was written into the folder outside the tree.");
    }

    /// <summary>(a) A junction inside a tree pointing at an outside folder: delete and copy refuse, outside untouched.</summary>
    private static void TestJunctionOutOfTreeRefused()
    {
        var root = Path.Combine(Path.GetTempPath(), "mkwc-reparse-" + Guid.NewGuid().ToString("N"));
        try
        {
            var outside = Path.Combine(root, "outside");
            Directory.CreateDirectory(outside);
            var sentinel = Path.Combine(outside, "sentinel.txt");
            File.WriteAllText(sentinel, "keep me");

            var tree = Path.Combine(root, "tree");
            Directory.CreateDirectory(Path.Combine(tree, "a"));
            var regular = Path.Combine(tree, "a", "file.txt");
            File.WriteAllText(regular, "inside");
            CreateJunction(Path.Combine(tree, "a", "link"), outside);

            ExpectRefused("Delete", () => FileSystemUtilities.DeleteDirectoryIfExists(tree));
            ExpectSentinel(sentinel);
            if (!File.Exists(regular))
                throw new Exception("Delete removed part of the tree before refusing (it must check the whole tree first).");

            var copy = Path.Combine(root, "copy");
            ExpectRefused("Copy from a linked tree", () => FileSystemUtilities.CopyDirectory(tree, copy));
            ExpectSentinel(sentinel);
            if (Directory.Exists(copy))
                throw new Exception("Copy created its destination before checking the source.");

            var source = Path.Combine(root, "source");
            Directory.CreateDirectory(source);
            File.WriteAllText(Path.Combine(source, "link"), "would land outside");
            var linkedDestination = Path.Combine(root, "linked-destination");
            Directory.CreateDirectory(linkedDestination);
            CreateJunction(Path.Combine(linkedDestination, "link"), outside);
            ExpectRefused("Copy into a linked destination",
                () => FileSystemUtilities.CopyDirectory(source, linkedDestination));
            ExpectSentinel(sentinel);

            var linkedRoot = Path.Combine(root, "linked-root");
            CreateJunction(linkedRoot, outside);
            ExpectRefused("Delete of a junction itself", () => FileSystemUtilities.DeleteDirectoryIfExists(linkedRoot));
            ExpectSentinel(sentinel);
        }
        finally
        {
            RemoveJunctions(root);
            if (Directory.Exists(root)) Directory.Delete(root, recursive: true);
        }
    }

    /// <summary>(b) A junction cycle (a link to its own ancestor): delete and copy refuse promptly, no hang.</summary>
    private static void TestJunctionCycleDoesNotHang()
    {
        var root = Path.Combine(Path.GetTempPath(), "mkwc-cycle-" + Guid.NewGuid().ToString("N"));
        try
        {
            var tree = Path.Combine(root, "tree");
            Directory.CreateDirectory(Path.Combine(tree, "deep"));
            File.WriteAllText(Path.Combine(tree, "deep", "file.txt"), "x");
            CreateJunction(Path.Combine(tree, "deep", "loop"), tree);

            foreach (var (what, action) in new (string, Action)[]
                     {
                         ("Delete", () => FileSystemUtilities.DeleteDirectoryIfExists(tree)),
                         ("Copy", () => FileSystemUtilities.CopyDirectory(tree, Path.Combine(root, "copy")))
                     })
            {
                var task = Task.Run(() => ExpectRefused(what + " of a cyclic tree", action));
                if (!task.Wait(TimeSpan.FromSeconds(15)))
                    throw new Exception(what + " of a tree with a junction cycle did not finish in 15 s.");
            }
            if (!File.Exists(Path.Combine(tree, "deep", "file.txt")))
                throw new Exception("Delete removed part of a cyclic tree.");
        }
        finally
        {
            RemoveJunctions(root);
            if (Directory.Exists(root)) Directory.Delete(root, recursive: true);
        }
    }

    /// <summary>
    /// (c) A moved portable installation whose native-build cleanup fails (a junction inside it) is not recorded
    /// as healed, so the next launch retries; once the cleanup can succeed, healing completes.
    /// </summary>
    private static void TestPortableMoveRetriesFailedCleanup()
    {
        var root = Path.Combine(Path.GetTempPath(), "mkwc-move-retry-" + Guid.NewGuid().ToString("N"));
        try
        {
            var outside = Path.Combine(root, "outside");
            Directory.CreateDirectory(outside);
            var sentinel = Path.Combine(outside, "sentinel.txt");
            File.WriteAllText(sentinel, "keep me");

            var install = Path.Combine(root, "Install");
            var nativeBuild = Path.Combine(install, "BuildWorkspace", "native-build");
            Directory.CreateDirectory(nativeBuild);
            File.WriteAllText(Path.Combine(nativeBuild, "CMakeCache.txt"),
                "CMAKE_HOME_DIRECTORY:INTERNAL=D:/Old/Install/BuildWorkspace/runtime");
            var link = Path.Combine(nativeBuild, "linked");
            CreateJunction(link, outside);
            var statePath = Path.Combine(install, "install-state.json");
            JsonState.Write(statePath, new InstallState { InstallDir = "D:\\Old\\Install" });
            PortableRoot.Create(root);
            var portable = new Installation(install);

            ExpectRefused("Healing with an unremovable native build", () => PortableInstallHealing.HealMovedInstall(portable));
            ExpectSentinel(sentinel);
            var state = portable.ReadInstallState();
            if (state is null || !state.InstallDir.Equals("D:\\Old\\Install", StringComparison.OrdinalIgnoreCase))
                throw new Exception("The move was recorded although the native build cleanup failed.");
            if (!Directory.Exists(nativeBuild))
                throw new Exception("The native build directory vanished although its cleanup was refused.");

            Directory.Delete(link); // the user removes the link; the next launch retries
            if (!PortableInstallHealing.HealMovedInstall(portable))
                throw new Exception("The next launch did not retry the unfinished move.");
            state = portable.ReadInstallState();
            if (state is null || !state.InstallDir.Equals(portable.Root, StringComparison.OrdinalIgnoreCase))
                throw new Exception("The retried move did not record the new location.");
            if (Directory.Exists(nativeBuild))
                throw new Exception("The retried move kept the native build cache.");
            ExpectSentinel(sentinel);
        }
        finally
        {
            RemoveJunctions(root);
            if (Directory.Exists(root)) Directory.Delete(root, recursive: true);
        }
    }
}
