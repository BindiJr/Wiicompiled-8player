using System.Globalization;
using System.Text.RegularExpressions;
using Translator.Core;
using Xunit;

namespace Translator.Tests;

/// <summary>
/// The committed hook fingerprint table (runtime/src/mods/hook_fingerprints_ntsc_u.inc, written by
/// <c>translator emit-hook-fingerprints</c>) must list exactly the addresses the runtime hooks today. It drifted
/// once: 15 hooks without a row and one row for a removed hook, with no test noticing (docs/8-player doc 79, X6).
/// Only addresses are compared, so no game files are needed; the hashes still need the generator.
/// </summary>
public sealed class HookFingerprintTableTests
{
    const string Regenerate =
        "Regenerate runtime/src/mods/hook_fingerprints_ntsc_u.inc: translator emit-hook-fingerprints " +
        "--project projects/mkwii-ntsc-u/recomp.yml --native-source-dir runtime/src --out <that file> " +
        "(needs the extracted main.dol and StaticR.rel).";

    [Fact]
    public void CommittedTableListsExactlyTheHookedAddresses()
    {
        var root = ProjectPathsForTests.FindRepositoryRoot();
        var tablePath = Path.Combine(root, "runtime", "src", "mods", "hook_fingerprints_ntsc_u.inc");
        var rows = new SortedSet<uint>();
        foreach (Match match in Regex.Matches(File.ReadAllText(tablePath), @"^MKW_HOOK_FP\(([0-9A-Fa-f]{8}),", RegexOptions.Multiline))
            Assert.True(rows.Add(uint.Parse(match.Groups[1].Value, NumberStyles.HexNumber, CultureInfo.InvariantCulture)),
                $"The table lists 0x{match.Groups[1].Value} twice.");
        Assert.NotEmpty(rows);

        var hooked = new SortedSet<uint>(RuntimeNativeIndexBuilder.Build(Path.Combine(root, "runtime", "src"))
            .Registrations.Where(static r => !r.IsTranslatedOverride).Select(static r => r.Address));

        var rowsWithoutHook = rows.Except(hooked).Select(static a => $"0x{a:X8}").ToArray();
        var hooksWithoutRow = hooked.Except(rows).Select(static a => $"0x{a:X8}").ToArray();
        Assert.True(rowsWithoutHook.Length == 0,
            $"Rows for addresses nothing hooks any more: {string.Join(", ", rowsWithoutHook)}. {Regenerate}");
        Assert.True(hooksWithoutRow.Length == 0,
            $"Hooked addresses with no row: {string.Join(", ", hooksWithoutRow)}. {Regenerate}");
    }
}
