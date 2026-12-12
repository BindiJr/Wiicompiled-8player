using System.Net.Http.Headers;
using System.Text.Json;

namespace WiiCompiled.Setup.Windows;

/// <summary>
/// Before the game starts from the shortcut, asks GitHub for the newest release of this product. When it
/// is newer than the installed setup, the launcher passes its version and download page to the game in
/// <see cref="VersionVariable"/> and <see cref="UrlVariable"/>, and the game shows a quiet notice on its
/// startup screen and in the F10 bar (runtime/src/update_notice.cpp). Nothing is downloaded or installed,
/// and nothing blocks: offline, a private or renamed repository, a rate limit or an unreadable answer all
/// mean "no update", within a few seconds.
/// </summary>
internal static class UpdateCheck
{
    public const string VersionVariable = "WIICOMPILED_UPDATE_AVAILABLE";
    public const string UrlVariable = "WIICOMPILED_UPDATE_URL";

    private const string LatestReleaseApi =
        "https://api.github.com/repos/" + ProductIdentity.ReleasesRepository + "/releases/latest";

    /// <summary>The latest release's version when it is newer than this setup, otherwise null.</summary>
    public static string? NewerReleaseVersion()
    {
        if (Environment.GetEnvironmentVariable("WIICOMPILED_NO_UPDATE_CHECK") is { Length: > 0 }) return null;
        try
        {
            var latest = FetchLatestTag();
            return latest is not null && IsNewer(latest, ProductInfo.Version) ? latest : null;
        }
        catch
        {
            // An update check must never stop the game from starting.
            return null;
        }
    }

    private static string? FetchLatestTag()
    {
        using var http = new HttpClient { Timeout = TimeSpan.FromSeconds(4) };
        http.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("WiiCompiled12P-Setup", "1"));
        http.DefaultRequestHeaders.Accept.Add(new MediaTypeWithQualityHeaderValue("application/vnd.github+json"));
        using var response = http.GetAsync(LatestReleaseApi).GetAwaiter().GetResult();
        if (!response.IsSuccessStatusCode) return null;
        using var document = JsonDocument.Parse(response.Content.ReadAsStringAsync().GetAwaiter().GetResult());
        if (!document.RootElement.TryGetProperty("tag_name", out var tag)) return null;
        var text = tag.GetString();
        return string.IsNullOrWhiteSpace(text) ? null : text.Trim().TrimStart('v', 'V');
    }

    /// <summary>
    /// Compares <c>major.minor.patch[-12p.N]</c>: the upstream base version first, then the fork's series
    /// (releases up to 0.9.7-8p.1 were "8p", later ones "12p", and 12p is the newer series), then the
    /// release number in it. A version without a suffix counts as older than the same base with one.
    /// Anything that doesn't parse is never "newer".
    /// </summary>
    internal static bool IsNewer(string candidate, string installed)
    {
        if (!TryParse(candidate, out var a) || !TryParse(installed, out var b)) return false;
        return (a.Base, a.Series, a.Fork).CompareTo((b.Base, b.Series, b.Fork)) > 0;
    }

    private static bool TryParse(string text, out (Version Base, int Series, int Fork) version)
    {
        version = default;
        text = text.Split('+')[0];
        var dash = text.IndexOf('-');
        var core = dash < 0 ? text : text[..dash];
        if (!Version.TryParse(core, out var baseVersion)) return false;
        var series = 0;
        var fork = 0;
        if (dash >= 0)
        {
            var suffix = text[(dash + 1)..];
            var dot = suffix.LastIndexOf('.');
            if (dot < 0 || !int.TryParse(suffix[(dot + 1)..], out fork)) return false;
            // "8p" -> 8, "12p" -> 12; a label without a leading number sorts with the oldest series.
            var digits = new string(suffix[..dot].TakeWhile(char.IsDigit).ToArray());
            if (digits.Length != 0 && !int.TryParse(digits, out series)) return false;
        }
        version = (baseVersion, series, fork);
        return true;
    }
}
