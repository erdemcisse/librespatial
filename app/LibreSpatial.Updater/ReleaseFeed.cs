// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
using System.Net;
using System.Text.Json;

namespace LibreSpatial.Updater;

/// <summary>
/// Reads the release feed. One request, one ETag, no retries inside a call —
/// the caller decides when to ask again. See docs/DISTRIBUTION.md for the contract.
/// </summary>
public sealed class ReleaseFeed
{
    public const string ApiVersion = "2022-11-28";
    public const string UserAgentProduct = "LibreSpatial-Updater";

    /// <summary>A cached answer younger than this is served without any request.</summary>
    public static readonly TimeSpan CacheWindow = TimeSpan.FromHours(24);

    /// <summary>How long to wait after a refusal that carried no hint of its own.</summary>
    public static readonly TimeSpan DefaultBackoff = TimeSpan.FromMinutes(15);

    /// <summary>Never wait longer than this, however many refusals arrive in a row.</summary>
    public static readonly TimeSpan MaxBackoff = TimeSpan.FromHours(24);

    private const string ApiRoot = "https://api.github.com/repos";

    private readonly HttpClient _http;
    private readonly IClock _clock;
    private readonly UpdaterStore _store;
    private readonly Func<string?> _resolveRepository;

    /// <param name="repository">
    /// Test seam: the store override, then the stamp in this assembly. A self-test passes a
    /// provider to exercise the unstamped path on a build that carries a stamp (the release
    /// job builds with -p:UpdateRepository, so the real value is never reliable in tests).
    /// </param>
    public ReleaseFeed(HttpClient http, IClock? clock = null, UpdaterStore? store = null, Func<string?>? repository = null)
    {
        _http = http;
        _clock = clock ?? new SystemClock();
        _store = store ?? new UpdaterStore();
        _resolveRepository = repository ?? (() => _store.RepositoryOverride ?? UpdateRepository.FromAssembly());
    }

    /// <summary>The feed address for a repository; also the cache key.</summary>
    public static string UrlFor(string repository, bool allowPrerelease) =>
        allowPrerelease
            ? $"{ApiRoot}/{repository}/releases?per_page=20"
            : $"{ApiRoot}/{repository}/releases/latest";

    public async Task<UpdateCheckResult> GetLatestAsync(
        SemVer current,
        UpdaterSettings? settings = null,
        string? userAgentVersion = null,
        bool force = false,
        CancellationToken cancellationToken = default)
    {
        settings ??= _store.LoadSettings();
        var now = _clock.UtcNow;

        // The repository is a build-time value; a self-test may override it in memory.
        var raw = _resolveRepository();
        var repository = UpdateRepository.Normalize(raw);
        if (repository is null)
        {
            return UpdateCheckResult.Failure(
                raw is null
                    ? "this build carries no update repository; rebuild with -p:UpdateRepository=OWNER/REPO"
                    : $"the update repository '{raw}' is not OWNER/REPO",
                now);
        }

        var url = UrlFor(repository, settings.AllowPrerelease);

        // Backoff is a promise made to the feed: it holds even for a forced check.
        if (settings.NextAllowedUtc is { } blockedUntil && blockedUntil > now)
        {
            return new UpdateCheckResult(
                UpdateStatus.RateLimited, null, $"no request before {blockedUntil:O}", now, blockedUntil - now);
        }

        var cached = _store.LoadCache(url);

        // At most one request per CacheWindow unless the caller forces a check.
        if (!force && cached is not null && now - cached.FetchedAtUtc < CacheWindow)
            return CachedAnswer(cached, current, settings, now, "cached answer");

        using var request = new HttpRequestMessage(HttpMethod.Get, url);
        request.Headers.TryAddWithoutValidation(
            "User-Agent",
            $"{UserAgentProduct}/{userAgentVersion ?? current.ToString()}");
        request.Headers.TryAddWithoutValidation("Accept", "application/vnd.github+json");
        request.Headers.TryAddWithoutValidation("X-GitHub-Api-Version", ApiVersion);

        // Every request revalidates when we hold an ETag for this exact URL.
        if (cached is { Etag.Length: > 0 })
            request.Headers.TryAddWithoutValidation("If-None-Match", cached.Etag);

        HttpResponseMessage response;
        try
        {
            response = await _http.SendAsync(
                request, HttpCompletionOption.ResponseHeadersRead, cancellationToken).ConfigureAwait(false);
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or OperationCanceledException)
        {
            return UpdateCheckResult.Failure($"network: {ex.Message}", now);
        }

        using (response)
        {
            var status = (int)response.StatusCode;

            if (response.StatusCode == HttpStatusCode.NotModified)
            {
                if (cached is null)
                    return UpdateCheckResult.Failure(
                        "upstream said not modified but there is no cached answer for this feed", now);

                // A 304 is a successful check: it refreshes the cache time and lifts the backoff.
                var refreshed = cached with { FetchedAtUtc = now };
                _store.SaveCache(url, refreshed);
                settings.LastCheckUtc = now;
                settings.NextAllowedUtc = null;
                settings.Etag = cached.Etag;
                PersistState(now, nextAllowed: null, etag: cached.Etag);
                _store.SetConsecutiveFailures(0);
                return CachedAnswer(refreshed, current, settings, now, "cached answer, not modified upstream");
            }

            if (status is 403 or 429)
                return BackOff(response, settings, now);

            if (response.StatusCode == HttpStatusCode.NotFound)
            {
                settings.LastCheckUtc = now;
                settings.NextAllowedUtc = null;
                PersistState(now, nextAllowed: null, etag: null);
                _store.SetConsecutiveFailures(0);
                return new UpdateCheckResult(
                    UpdateStatus.NoRelease, null, $"no published release at {repository}", now);
            }

            if (!response.IsSuccessStatusCode)
                return UpdateCheckResult.Failure(
                    $"the feed answered {(int)response.StatusCode} {response.ReasonPhrase}", now);

            var body = await response.Content.ReadAsStringAsync(cancellationToken).ConfigureAwait(false);
            var parsed = Evaluate(body, current, settings.AllowPrerelease, out var parseError);
            if (parseError is not null)
                return UpdateCheckResult.Failure(parseError, now);

            var etag = response.Headers.ETag?.Tag ?? "";
            _store.SaveCache(url, new FeedCache(etag, now, body));
            settings.Etag = etag;
            settings.LastCheckUtc = now;
            settings.NextAllowedUtc = null;
            PersistState(now, nextAllowed: null, etag: etag);
            _store.SetConsecutiveFailures(0);

            if (parsed.Release is null)
                return new UpdateCheckResult(UpdateStatus.UpToDate, null, "no suitable release", now);

            return parsed.IsNewer
                ? new UpdateCheckResult(
                    UpdateStatus.Available, parsed.Release, $"{parsed.Release.Version} is available", now)
                : new UpdateCheckResult(
                    UpdateStatus.UpToDate, parsed.Release, $"up to date at {current}", now);
        }
    }

    /// <summary>Persist the wait, say how long it is, and make no request.</summary>
    private UpdateCheckResult BackOff(HttpResponseMessage response, UpdaterSettings settings, DateTimeOffset now)
    {
        var failures = _store.ConsecutiveFailures + 1;
        var hint = ReadRetryAfter(response, now) ?? DefaultBackoff;
        if (hint < TimeSpan.Zero)
            hint = TimeSpan.Zero;

        var scaled = hint.Ticks * Math.Pow(2, Math.Min(failures - 1, 16));
        var delay = scaled >= MaxBackoff.Ticks ? MaxBackoff : TimeSpan.FromTicks((long)scaled);
        var until = now + delay;

        settings.NextAllowedUtc = until;
        PersistState(lastCheck: null, nextAllowed: until, etag: null);
        _store.SetConsecutiveFailures(failures);

        return new UpdateCheckResult(
            UpdateStatus.RateLimited, null, $"the feed refused the request; no request before {until:O}", now, delay);
    }

    /// <summary>
    /// Persist only the fields a check owns. Preferences such as allowPrerelease
    /// belong to the user, so a per-run override must never reach the file.
    /// </summary>
    private void PersistState(DateTimeOffset? lastCheck, DateTimeOffset? nextAllowed, string? etag)
    {
        var stored = _store.LoadSettings();
        if (lastCheck is { } value)
            stored.LastCheckUtc = value;
        stored.NextAllowedUtc = nextAllowed;
        if (etag is not null)
            stored.Etag = etag;
        _store.SaveSettings(stored);
    }

    private UpdateCheckResult CachedAnswer(
        FeedCache cached,
        SemVer current,
        UpdaterSettings settings,
        DateTimeOffset now,
        string why)
    {
        var verdict = Evaluate(cached.Payload, current, settings.AllowPrerelease);
        if (verdict.Release is null)
            return new UpdateCheckResult(UpdateStatus.NotModified, null, $"{why}, no suitable release", now);

        return new UpdateCheckResult(
            UpdateStatus.NotModified,
            verdict.Release,
            verdict.IsNewer
                ? $"{verdict.Release.Version} is available ({why})"
                : $"up to date at {current} ({why})",
            now);
    }

    private readonly record struct Verdict(ReleaseInfo? Release, bool IsNewer);

    private static Verdict Evaluate(string payload, SemVer current, bool allowPrerelease) =>
        Evaluate(payload, current, allowPrerelease, out _);

    private static Verdict Evaluate(string payload, SemVer current, bool allowPrerelease, out string? error)
    {
        error = null;
        try
        {
            using var doc = JsonDocument.Parse(payload);
            var release = doc.RootElement.ValueKind == JsonValueKind.Array
                ? ParseList(doc.RootElement, allowPrerelease)
                : ParseOne(doc.RootElement, allowPrerelease);
            if (release is null)
                return new Verdict(null, false);
            return new Verdict(release, release.Version > current);
        }
        catch (JsonException ex)
        {
            error = $"malformed release payload: {ex.Message}";
            return new Verdict(null, false);
        }
    }

    private static ReleaseInfo? ParseList(JsonElement array, bool allowPrerelease)
    {
        ReleaseInfo? best = null;
        foreach (var element in array.EnumerateArray())
        {
            var candidate = ParseOne(element, allowPrerelease, out var draft);
            if (draft || candidate is null)
                continue;
            if (best is null || candidate.Version > best.Version)
                best = candidate;
        }
        return best;
    }

    private static ReleaseInfo? ParseOne(JsonElement element, bool allowPrerelease) =>
        ParseOne(element, allowPrerelease, out _);

    private static ReleaseInfo? ParseOne(JsonElement element, bool allowPrerelease, out bool draft)
    {
        draft = false;
        if (element.ValueKind != JsonValueKind.Object)
            return null;

        draft = TryBool(element, "draft");
        var prerelease = TryBool(element, "prerelease");
        if (prerelease && !allowPrerelease)
            return null;

        var tag = TryString(element, "tag_name");
        if (tag is null || !SemVer.TryParse(tag, out var version))
            return null;

        var assets = new List<ReleaseAsset>();
        if (element.TryGetProperty("assets", out var assetArray) && assetArray.ValueKind == JsonValueKind.Array)
        {
            foreach (var asset in assetArray.EnumerateArray())
            {
                var name = TryString(asset, "name");
                var url = TryString(asset, "browser_download_url");
                if (name is null || url is null)
                    continue;
                var size = asset.TryGetProperty("size", out var s) && s.TryGetInt64(out var parsedSize) ? parsedSize : 0;
                assets.Add(new ReleaseAsset(name, url, size, TryString(asset, "digest")));
            }
        }

        DateTimeOffset? published = null;
        if (TryString(element, "published_at") is { } iso && DateTimeOffset.TryParse(iso, out var parsedDate))
            published = parsedDate;

        return new ReleaseInfo(
            tag,
            version,
            TryString(element, "name") ?? tag,
            TryString(element, "body") ?? "",
            published,
            prerelease,
            assets);
    }

    private static string? TryString(JsonElement element, string name) =>
        element.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.String
            ? value.GetString()
            : null;

    private static bool TryBool(JsonElement element, string name) =>
        element.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.True;

    private static TimeSpan? ReadRetryAfter(HttpResponseMessage response, DateTimeOffset now)
    {
        if (response.Headers.RetryAfter?.Delta is { } delta)
            return delta;

        if (response.Headers.TryGetValues("X-RateLimit-Reset", out var values)
            && long.TryParse(values.FirstOrDefault(), out var epoch))
        {
            var reset = DateTimeOffset.FromUnixTimeSeconds(epoch);
            return reset > now ? reset - now : TimeSpan.Zero;
        }

        return null;
    }
}
