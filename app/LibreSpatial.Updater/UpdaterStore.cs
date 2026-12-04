// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace LibreSpatial.Updater;

/// <summary>
/// User-visible updater preferences, serialised to settings.json in exactly the
/// shape docs/DISTRIBUTION.md section 5 defines: camelCase, no repository.
/// </summary>
public sealed class UpdaterSettings
{
    public bool AutoCheck { get; set; } = true;
    public bool AllowPrerelease { get; set; }
    public DateTimeOffset? LastCheckUtc { get; set; }
    public DateTimeOffset? NextAllowedUtc { get; set; }
    public string Etag { get; set; } = "";
}

/// <summary>One cached feed answer, kept for offline use and 304 handling.</summary>
public sealed record FeedCache(string Etag, DateTimeOffset FetchedAtUtc, string Payload);

/// <summary>feed-cache.json: one answer per request URL, plus the backoff counter.</summary>
internal sealed class FeedCacheFile
{
    public Dictionary<string, FeedCache> Entries { get; set; } = new(StringComparer.Ordinal);
    public int ConsecutiveFailures { get; set; }
}

/// <summary>
/// Everything the updater touches on disk. Root is overridable so tests never
/// write into the real profile; the repository override exists for the same
/// reason (a self-test must not depend on how the product was built).
/// </summary>
public sealed class UpdaterStore
{
    private static readonly JsonSerializerOptions Json = new()
    {
        WriteIndented = true,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        PropertyNameCaseInsensitive = true,
    };

    private static readonly UTF8Encoding Utf8NoBom = new(encoderShouldEmitUTF8Identifier: false);

    public string Root { get; }
    public string SettingsPath => Path.Combine(Root, "settings.json");
    public string CachePath => Path.Combine(Root, "feed-cache.json");
    public string UpdatesRoot => Path.Combine(Root, "updates");

    /// <summary>Feed repository for this instance only; never persisted.</summary>
    public string? RepositoryOverride { get; }

    public UpdaterStore(string? rootOverride = null, string? repositoryOverride = null)
    {
        Root = rootOverride ?? Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            "LibreSpatial");
        RepositoryOverride = repositoryOverride;
    }

    public UpdaterSettings LoadSettings() =>
        Read<UpdaterSettings>(SettingsPath) ?? new UpdaterSettings();

    public void SaveSettings(UpdaterSettings settings) => Write(SettingsPath, settings);

    /// <summary>The cached answer for one request URL, or null.</summary>
    public FeedCache? LoadCache(string url) =>
        ReadCacheFile().Entries.TryGetValue(url, out var entry) ? entry : null;

    public void SaveCache(string url, FeedCache cache)
    {
        var file = ReadCacheFile();
        file.Entries[url] = cache;
        Write(CachePath, file);
    }

    /// <summary>How many refusals arrived in a row; the backoff doubles on each.</summary>
    public int ConsecutiveFailures => ReadCacheFile().ConsecutiveFailures;

    public void SetConsecutiveFailures(int failures)
    {
        var file = ReadCacheFile();
        file.ConsecutiveFailures = failures;
        Write(CachePath, file);
    }

    public void ClearCache()
    {
        if (File.Exists(CachePath))
            File.Delete(CachePath);
    }

    /// <summary>Per-version download folder; safe to delete at any time.</summary>
    public string UpdatesDirectory(SemVer version) => Path.Combine(UpdatesRoot, version.ToString());

    /// <summary>
    /// One update at a time. Returns null when another process holds the lock,
    /// which the caller reports as "busy" instead of downloading twice.
    /// </summary>
    public FileStream? TryLock()
    {
        Directory.CreateDirectory(UpdatesRoot);
        try
        {
            return new FileStream(
                Path.Combine(UpdatesRoot, ".lock"),
                FileMode.OpenOrCreate,
                FileAccess.ReadWrite,
                FileShare.None,
                bufferSize: 1,
                FileOptions.DeleteOnClose);
        }
        catch (IOException)
        {
            return null;
        }
        catch (UnauthorizedAccessException)
        {
            return null;
        }
    }

    private FeedCacheFile ReadCacheFile() => Read<FeedCacheFile>(CachePath) ?? new FeedCacheFile();

    private static T? Read<T>(string path) where T : class
    {
        try
        {
            if (!File.Exists(path))
                return null;
            return JsonSerializer.Deserialize<T>(File.ReadAllText(path, Utf8NoBom), Json);
        }
        catch (Exception ex) when (ex is IOException or JsonException or UnauthorizedAccessException)
        {
            return null; // a corrupt settings file must never stop the app
        }
    }

    private static void Write<T>(string path, T value)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var temp = path + ".tmp";
        File.WriteAllText(temp, JsonSerializer.Serialize(value, Json), Utf8NoBom);
        File.Move(temp, path, overwrite: true);
    }
}
