using System.Diagnostics;
using System.Net.Http.Headers;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace WiiCompiled.Setup.Windows;

/// <summary>
/// Before the game starts from the shortcut, asks GitHub for the newest release of this product and, if
/// it is newer than the installed setup, offers to open its download page. Never downloads or installs
/// anything itself, and never delays the game by more than a few seconds: offline, a private or
/// renamed repository, a rate limit or an unreadable answer all mean "no update".
/// "No" remembers that version, so the same release is offered once.
/// </summary>
internal static class UpdateCheck
{
    private const string LatestReleaseApi =
        "https://api.github.com/repos/" + ProductIdentity.ReleasesRepository + "/releases/latest";

    public static void OfferIfNewer(string dataDirectory)
    {
        if (Environment.GetEnvironmentVariable("WIICOMPILED_NO_UPDATE_CHECK") is { Length: > 0 }) return;
        try
        {
            var latest = FetchLatestTag();
            if (latest is null || !IsNewer(latest, ProductInfo.Version)) return;

            var skipFile = Path.Combine(dataDirectory, "update-skipped.txt");
            if (File.Exists(skipFile) && File.ReadAllText(skipFile).Trim() == latest) return;

            var answer = MessageBoxW(IntPtr.Zero,
                $"{ProductInfo.Name} {latest} is available (you have {ProductInfo.Version}).\n\n" +
                "Open the download page? Download the new setup and run it; your settings and saves are kept.\n\n" +
                "Choose No to start the game now and not be asked about this version again.",
                $"{ProductInfo.Name} update", MbYesNo | MbIconInformation | MbSetForeground);
            if (answer == IdYes)
            {
                Process.Start(new ProcessStartInfo(ProductIdentity.ReleasesUrl + "/latest") { UseShellExecute = true })
                    ?.Dispose();
            }
            else if (answer == IdNo)
            {
                Directory.CreateDirectory(dataDirectory);
                File.WriteAllText(skipFile, latest);
            }
        }
        catch
        {
            // An update check must never stop the game from starting.
        }
    }

    private static string? FetchLatestTag()
    {
        using var http = new HttpClient { Timeout = TimeSpan.FromSeconds(4) };
        http.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("WiiCompiled8P-Setup", "1"));
        http.DefaultRequestHeaders.Accept.Add(new MediaTypeWithQualityHeaderValue("application/vnd.github+json"));
        using var response = http.GetAsync(LatestReleaseApi).GetAwaiter().GetResult();
        if (!response.IsSuccessStatusCode) return null;
        using var document = JsonDocument.Parse(response.Content.ReadAsStringAsync().GetAwaiter().GetResult());
        if (!document.RootElement.TryGetProperty("tag_name", out var tag)) return null;
        var text = tag.GetString();
        return string.IsNullOrWhiteSpace(text) ? null : text.Trim().TrimStart('v', 'V');
    }

    /// <summary>
    /// Compares <c>major.minor.patch[-8p.N]</c>: the upstream base version first, then the fork's release
    /// number. A version without a suffix counts as older than the same base with one. Anything that
    /// doesn't parse is never "newer".
    /// </summary>
    internal static bool IsNewer(string candidate, string installed)
    {
        if (!TryParse(candidate, out var a) || !TryParse(installed, out var b)) return false;
        var byBase = a.Base.CompareTo(b.Base);
        return byBase != 0 ? byBase > 0 : a.Fork > b.Fork;
    }

    private static bool TryParse(string text, out (Version Base, int Fork) version)
    {
        version = default;
        text = text.Split('+')[0];
        var dash = text.IndexOf('-');
        var core = dash < 0 ? text : text[..dash];
        if (!Version.TryParse(core, out var baseVersion)) return false;
        var fork = 0;
        if (dash >= 0)
        {
            var suffix = text[(dash + 1)..];
            var dot = suffix.LastIndexOf('.');
            if (dot < 0 || !int.TryParse(suffix[(dot + 1)..], out fork)) return false;
        }
        version = (baseVersion, fork);
        return true;
    }

    private const uint MbYesNo = 0x4, MbIconInformation = 0x40, MbSetForeground = 0x10000;
    private const int IdYes = 6, IdNo = 7;

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int MessageBoxW(IntPtr hWnd, string text, string caption, uint type);
}
