// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
namespace LibreSpatial.Updater;

/// <summary>One file attached to a GitHub release.</summary>
public sealed record ReleaseAsset(string Name, string DownloadUrl, long Size, string? Digest)
{
    /// <summary>GitHub reports digests as <c>sha256:&lt;hex&gt;</c> when it has them.</summary>
    public string? Sha256 =>
        Digest is { Length: > 7 } d && d.StartsWith("sha256:", StringComparison.OrdinalIgnoreCase)
            ? d.Substring(7).ToLowerInvariant()
            : null;
}

/// <summary>The parts of a GitHub release the updater is allowed to look at.</summary>
public sealed record ReleaseInfo(
    string Tag,
    SemVer Version,
    string Name,
    string Body,
    DateTimeOffset? PublishedAt,
    bool Prerelease,
    IReadOnlyList<ReleaseAsset> Assets)
{
    public ReleaseAsset? FindAsset(string exactName) =>
        Assets.FirstOrDefault(a => string.Equals(a.Name, exactName, StringComparison.OrdinalIgnoreCase));

    public ReleaseAsset? FindAssetEndingWith(string suffix) =>
        Assets.FirstOrDefault(a => a.Name.EndsWith(suffix, StringComparison.OrdinalIgnoreCase));
}

public enum UpdateStatus
{
    /// <summary>Checked, nothing newer.</summary>
    UpToDate,
    /// <summary>A newer release with an installable MSI is available.</summary>
    Available,
    /// <summary>Not modified since the cached check (HTTP 304).</summary>
    NotModified,
    /// <summary>The repository has no published release yet (HTTP 404).</summary>
    NoRelease,
    /// <summary>API refused the request (403/429) — back off, do not retry in a loop.</summary>
    RateLimited,
    /// <summary>Network, TLS, DNS or parse failure. The app keeps working.</summary>
    Failed,
}

public sealed record UpdateCheckResult(
    UpdateStatus Status,
    ReleaseInfo? Release,
    string Message,
    DateTimeOffset CheckedAt,
    TimeSpan? RetryAfter = null)
{
    public static UpdateCheckResult Failure(string message, DateTimeOffset at) =>
        new(UpdateStatus.Failed, null, message, at);
}

/// <summary>Abstraction so the tests can drive time instead of sleeping.</summary>
public interface IClock
{
    DateTimeOffset UtcNow { get; }
}

public sealed class SystemClock : IClock
{
    public DateTimeOffset UtcNow => DateTimeOffset.UtcNow;
}
