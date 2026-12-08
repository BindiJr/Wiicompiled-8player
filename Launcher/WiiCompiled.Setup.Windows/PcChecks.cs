using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32;

namespace WiiCompiled.Setup.Windows;

/// <summary>
/// Things on this PC that cost the game frame time, looked at just before a game starts
/// (--launch-base / --launch-retro; --pc-checks prints the same list). An 8-screen race needs four cores to itself:
/// on Dec 7, 2026 a software updater and a graphics overlay, each using most of a core, were enough
/// to skew a day of measurements. Nothing is changed here, ever: each warning says what the user can do.
/// Every check fails quietly; a problem looking at the PC must never keep the game from starting.
/// </summary>
internal sealed record PcWarning(string Id, string Title, string WhatToDo);

internal sealed class PcChecksState
{
    /// <summary>Ids of warnings the user chose not to see again.</summary>
    public List<string> Hidden { get; set; } = [];
}

internal static class PcChecks
{
    /// <summary>Set to 1 to start the game without looking (scripts, tests).</summary>
    public const string SkipVariable = "WIICOMPILED_SKIP_PC_CHECKS";
    public const string StateFileName = "pc-checks.json";

    // A program this busy while nothing is being played takes a core's worth of time from the game.
    private const double BusyShareOfOneCpu = 0.20;
    private static readonly TimeSpan SampleTime = TimeSpan.FromMilliseconds(700);

    // Programs that draw over the game or record it. Process names, without ".exe".
    private static readonly (string Process, string Name)[] Overlays =
    [
        ("NVIDIA Overlay", "the NVIDIA overlay"), ("NVIDIA Share", "the NVIDIA overlay"),
        ("GameBar", "the Xbox Game Bar"), ("GameBarFTServer", "the Xbox Game Bar"),
        ("RTSS", "RivaTuner Statistics Server"), ("MSIAfterburner", "MSI Afterburner"),
        ("obs64", "OBS Studio"), ("Overwolf", "Overwolf"), ("Medal", "Medal")
    ];

    private static readonly Guid PowerSaverPlan = new("a1841308-3541-4fab-bc81-f71556f20b4a");
    private static readonly Guid BestEfficiencyMode = new("961cc777-2547-4f9d-8174-7d86181b8a7a");

    public static string StatePath(Installation installation) =>
        Path.Combine(RuntimeConfiguration.ConfigDirectory(installation.ConfigPath), StateFileName);

    /// <summary>Everything found right now, hidden or not. Takes about a second (CPU use is sampled).</summary>
    public static List<PcWarning> Find()
    {
        var found = new List<PcWarning>();
        Try(() => BusyPrograms(found));
        Try(() => PowerPlan(found));
        Try(() => RunningOverlays(found));
        Try(() => GameMode(found));
        Try(() => Battery(found));
        return found;
    }

    public static List<PcWarning> WithoutHidden(IEnumerable<PcWarning> warnings, PcChecksState state) =>
        warnings.Where(w => !state.Hidden.Contains(w.Id, StringComparer.OrdinalIgnoreCase)).ToList();

    public static string Describe(IReadOnlyList<PcWarning> warnings)
    {
        var text = new StringBuilder();
        for (var i = 0; i < warnings.Count; i++)
        {
            if (i != 0) text.AppendLine();
            text.AppendLine($"{i + 1}. {warnings[i].Title}");
            text.AppendLine($"    {warnings[i].WhatToDo}");
        }
        return text.ToString();
    }

    /// <summary>
    /// Before a game starts: shows what was found, unless hidden. Returns false when the user chose not
    /// to start. Never shown to a caller that cannot answer (no desktop, or <see cref="SkipVariable"/>).
    /// </summary>
    public static bool ConfirmBeforeLaunch(Installation installation)
    {
        try
        {
            if (!Environment.UserInteractive ||
                Environment.GetEnvironmentVariable(SkipVariable) is { Length: > 0 } skip && skip != "0")
                return true;
            var path = StatePath(installation);
            var state = JsonState.TryRead<PcChecksState>(path) ?? new PcChecksState();
            var warnings = WithoutHidden(Find(), state);
            if (warnings.Count == 0) return true;

            var text = "This PC may run the game slower than it could:\n\n" + Describe(warnings) +
                       "\nNothing has been changed.\n\n" +
                       "Yes: start the game.\n" +
                       "No: start the game and don't show " + (warnings.Count == 1 ? "this warning" : "these warnings") +
                       " again.\n" +
                       "Cancel: don't start, so you can fix it first.";
            const uint yesNoCancel = 0x3, warningIcon = 0x30, setForeground = 0x10000, topMost = 0x40000;
            var answer = MessageBoxW(IntPtr.Zero, text, ProductInfo.Name + ": before you play",
                yesNoCancel | warningIcon | setForeground | topMost);
            const int cancel = 2, no = 7;
            if (answer == cancel) return false;
            if (answer == no)
            {
                foreach (var warning in warnings)
                    if (!state.Hidden.Contains(warning.Id, StringComparer.OrdinalIgnoreCase))
                        state.Hidden.Add(warning.Id);
                JsonState.Write(path, state);
            }
            return true;
        }
        catch
        {
            return true;
        }
    }

    /// <summary><c>--pc-checks</c>: prints what a launch would warn about, and what is hidden.</summary>
    public static int Print(Installation installation, bool reset)
    {
        var path = StatePath(installation);
        if (reset)
        {
            if (File.Exists(path)) File.Delete(path);
            Console.Out.WriteLine("Hidden warnings are shown again.");
        }
        var state = JsonState.TryRead<PcChecksState>(path) ?? new PcChecksState();
        var found = Find();
        var shown = WithoutHidden(found, state);
        if (found.Count == 0)
        {
            Console.Out.WriteLine("Nothing on this PC is in the game's way.");
        }
        else
        {
            Console.Out.Write(Describe(found));
            foreach (var warning in found.Where(w => !shown.Contains(w)))
                Console.Out.WriteLine($"(hidden at launch: {warning.Title})");
        }
        if (state.Hidden.Count != 0)
            Console.Out.WriteLine($"Hidden warnings ({string.Join(", ", state.Hidden)}) are kept in {path}; " +
                                  "--pc-checks --reset-pc-checks shows them again.");
        return 0;
    }

    private static void Try(Action check)
    {
        try { check(); }
        catch { /* a check that cannot look says nothing */ }
    }

    private static void BusyPrograms(List<PcWarning> found)
    {
        var self = Environment.ProcessId;
        var before = new Dictionary<int, (string Name, TimeSpan Cpu)>();
        foreach (var process in Process.GetProcesses())
        {
            using (process)
            {
                try
                {
                    if (process.Id != self && process.Id != 0)
                        before[process.Id] = (process.ProcessName, process.TotalProcessorTime);
                }
                catch { /* protected system processes cannot be read */ }
            }
        }
        var watch = Stopwatch.StartNew();
        Thread.Sleep(SampleTime);
        var busy = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
        foreach (var process in Process.GetProcesses())
        {
            using (process)
            {
                try
                {
                    if (!before.TryGetValue(process.Id, out var earlier) || earlier.Name != process.ProcessName) continue;
                    var share = (process.TotalProcessorTime - earlier.Cpu).TotalSeconds / watch.Elapsed.TotalSeconds;
                    busy[process.ProcessName] = busy.GetValueOrDefault(process.ProcessName) + share;
                }
                catch { }
            }
        }
        var top = busy.Where(p => p.Value >= BusyShareOfOneCpu).OrderByDescending(p => p.Value).Take(4).ToList();
        if (top.Count == 0) return;
        var list = string.Join(", ", top.Select(p => $"{p.Key} ({p.Value * 100:0}% of a core)"));
        found.Add(new PcWarning("busy-programs",
            "Other programs are using the processor: " + list + ".",
            "Close them, or wait until they are done (updaters and installers usually finish in a few minutes)."));
    }

    private static void PowerPlan(List<PcWarning> found)
    {
        if (PowerGetActiveScheme(IntPtr.Zero, out var pointer) == 0 && pointer != IntPtr.Zero)
        {
            var plan = Marshal.PtrToStructure<Guid>(pointer);
            LocalFree(pointer);
            if (plan == PowerSaverPlan)
            {
                found.Add(new PcWarning("power-plan",
                    "Windows is on the \"Power saver\" power plan, which holds the processor back.",
                    "Control Panel > Power Options: choose Balanced or High performance."));
                return;
            }
        }
        if (PowerGetEffectiveOverlayScheme(out var mode) == 0 && mode == BestEfficiencyMode)
        {
            found.Add(new PcWarning("power-plan",
                "Windows' power mode is \"Best power efficiency\", which holds the processor back.",
                "Settings > System > Power: set Power mode to Balanced or Best performance."));
        }
    }

    private static void RunningOverlays(List<PcWarning> found)
    {
        var running = new List<string>();
        foreach (var (processName, name) in Overlays)
        {
            var processes = Process.GetProcessesByName(processName);
            foreach (var process in processes) process.Dispose();
            if (processes.Length != 0 && !running.Contains(name)) running.Add(name);
        }
        if (running.Count == 0) return;
        found.Add(new PcWarning("overlays",
            "Running, and able to draw over or record the game: " + string.Join(", ", running) + ".",
            "Turn the overlay off in that program's settings, or close the program, while you play."));
    }

    private static void GameMode(List<PcWarning> found)
    {
        // Missing means on: Windows turns Game Mode on by default.
        using var key = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\GameBar");
        if (key?.GetValue("AutoGameModeEnabled") is int value && value == 0)
        {
            found.Add(new PcWarning("game-mode",
                "Windows Game Mode is off, so Windows may run updates and background work while you play.",
                "Settings > Gaming > Game Mode: turn it on."));
        }
    }

    private static void Battery(List<PcWarning> found)
    {
        const byte noBattery = 128, unknown = 255, offline = 0;
        if (!GetSystemPowerStatus(out var status)) return;
        if (status.ACLineStatus == offline && status.BatteryFlag != noBattery && status.BatteryFlag != unknown)
        {
            found.Add(new PcWarning("battery",
                "This PC is running on battery, where most laptops slow the processor and graphics down.",
                "Plug it in."));
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct SystemPowerStatus
    {
        public byte ACLineStatus;
        public byte BatteryFlag;
        public byte BatteryLifePercent;
        public byte SystemStatusFlag;
        public uint BatteryLifeTime;
        public uint BatteryFullLifeTime;
    }

    [DllImport("kernel32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetSystemPowerStatus(out SystemPowerStatus status);

    [DllImport("kernel32.dll")]
    private static extern IntPtr LocalFree(IntPtr memory);

    [DllImport("powrprof.dll")]
    private static extern uint PowerGetActiveScheme(IntPtr userRootPowerKey, out IntPtr activePolicyGuid);

    [DllImport("powrprof.dll")]
    private static extern uint PowerGetEffectiveOverlayScheme(out Guid effectiveOverlayGuid);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int MessageBoxW(IntPtr owner, string text, string caption, uint type);
}
