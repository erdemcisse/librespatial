// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
using System.Net;

namespace LibreSpatial.Updater;

public sealed record DownloadResult(
    bool Ok,
    string? MsiPath,
    string Message,
    string? Expected = null,
    string? Actual = null);

/// <summary>
/// Downloads and verifies a release MSI. Verification happens before anything is
/// executed; a mismatch deletes the file instead of warning about it. One download
/// at a time: the store lock makes a second instance report busy and stop.
/// </summary>
public sealed class PackageDownloader
{
    private readonly HttpClient _http;
    private readonly UpdaterStore _store;

    public PackageDownloader(HttpClient http, UpdaterStore? store = null)
    {
        _http = http;
        _store = store ?? new UpdaterStore();
    }

    /// <summary>
    /// The download/apply policy: a release must be strictly newer than the running
    /// build. Only an explicit request may install an equal or older one.
    /// </summary>
    public static bool Accepts(SemVer current, SemVer candidate, bool allowDowngrade = false) =>
        allowDowngrade || candidate > current;

    public async Task<DownloadResult> DownloadAsync(
        ReleaseInfo release,
        SemVer current,
        bool allowDowngrade = false,
        CancellationToken cancellationToken = default)
    {
        // Policy first: a refused release must not touch the network or the disk.
        if (!Accepts(current, release.Version, allowDowngrade))
        {
            return new DownloadResult(
                false,
                null,
                $"{release.Version} is not newer than the running {current} (--allow-downgrade overrides this)");
        }

        using var held = _store.TryLock();
        if (held is null)
            return new DownloadResult(false, null, "another update is already running (updates.lock is held)");

        var msi = release.FindAssetEndingWith("-x64.msi")
                  ?? release.FindAssetEndingWith(".msi");
        if (msi is null)
            return new DownloadResult(false, null, "this release has no MSI asset");

        var sumsAsset = release.FindAsset(Sha.SumsAssetName);

        // A published digest is mandatory: no digest, no execution.
        string? expected = null;
        var sums = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (sumsAsset is not null)
        {
            var text = await GetTextAsync(sumsAsset.DownloadUrl, cancellationToken).ConfigureAwait(false);
            if (text is null)
            {
                return new DownloadResult(
                    false, null, $"could not download {Sha.SumsAssetName}; refusing to install unverified");
            }
            sums = Sha.ParseSums(text);
            sums.TryGetValue(msi.Name, out expected);
        }
        expected ??= msi.Sha256;

        if (expected is null)
            return new DownloadResult(false, null, "release publishes no SHA-256 for the MSI");

        var directory = _store.UpdatesDirectory(release.Version);
        Directory.CreateDirectory(directory);
        var target = Path.Combine(directory, msi.Name);

        if (File.Exists(target))
        {
            var existing = Sha.OfFile(target);
            if (Sha.Matches(expected, existing))
            {
                PackageIntegrity.WriteDigest(target, expected);
                return new DownloadResult(true, target, "already downloaded and verified");
            }
            File.Delete(target); // stale or tampered copy: start over
        }

        var partial = target + ".part";
        long downloaded = 0;
        try
        {
            using var response = await _http.GetAsync(
                msi.DownloadUrl, HttpCompletionOption.ResponseHeadersRead, cancellationToken).ConfigureAwait(false);
            if (response.StatusCode != HttpStatusCode.OK)
            {
                return new DownloadResult(
                    false, null, $"download failed: HTTP {(int)response.StatusCode}");
            }

            await using (var source = await response.Content.ReadAsStreamAsync(cancellationToken).ConfigureAwait(false))
            await using (var sink = new FileStream(
                partial, FileMode.Create, FileAccess.Write, FileShare.None, 81920, useAsync: true))
            {
                await source.CopyToAsync(sink, 81920, cancellationToken).ConfigureAwait(false);
                downloaded = sink.Length;
            }
        }
        catch (Exception ex) when (ex is HttpRequestException or IOException or TaskCanceledException)
        {
            TryDelete(partial);
            return new DownloadResult(false, null, $"download interrupted: {ex.Message}");
        }

        if (msi.Size > 0 && downloaded != msi.Size)
        {
            TryDelete(partial);
            return new DownloadResult(
                false, null, $"size mismatch: expected {msi.Size} bytes, got {downloaded}");
        }

        var actual = Sha.OfFile(partial);
        if (!Sha.Matches(expected, actual))
        {
            TryDelete(partial);
            return new DownloadResult(
                false,
                null,
                "SHA-256 mismatch: the download was discarded",
                expected,
                actual);
        }

        File.Move(partial, target, overwrite: true);
        PackageIntegrity.WriteDigest(target, expected);
        return new DownloadResult(true, target, $"verified {msi.Name}");
    }

    private async Task<string?> GetTextAsync(string url, CancellationToken cancellationToken)
    {
        try
        {
            using var response = await _http.GetAsync(url, cancellationToken).ConfigureAwait(false);
            if (!response.IsSuccessStatusCode)
                return null;
            return await response.Content.ReadAsStringAsync(cancellationToken).ConfigureAwait(false);
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException)
        {
            return null;
        }
    }

    private static void TryDelete(string path)
    {
        try
        {
            if (File.Exists(path))
                File.Delete(path);
        }
        catch (IOException)
        {
            // A leftover .part file is harmless; the next run overwrites it.
        }
    }
}
