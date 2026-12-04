// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
namespace LibreSpatial.Tray;

using System.Globalization;
using System.Text.Json;
using LibreSpatial.Updater;

/// <summary>What the hand-off helper recorded in <c>updates\&lt;version&gt;\result.json</c>.</summary>
public sealed record UpdateResult(string? Version, int ExitCode, string? LogPath)
{
    /// <summary>
    /// Null when the file is absent, unparsable, or carries no numeric <c>exitCode</c> - a missing
    /// code must never be read as a success.
    /// </summary>
    public static UpdateResult? Read(string path)
    {
        if (!File.Exists(path))
        {
            return null;
        }

        try
        {
            using JsonDocument document = JsonDocument.Parse(File.ReadAllBytes(path));
            JsonElement root = document.RootElement;
            if (root.ValueKind != JsonValueKind.Object
                || !root.TryGetProperty("exitCode", out JsonElement code)
                || code.ValueKind != JsonValueKind.Number
                || !code.TryGetInt32(out int exitCode))
            {
                return null;
            }

            return new UpdateResult(
                root.TryGetProperty("version", out JsonElement version) && version.ValueKind == JsonValueKind.String
                    ? version.GetString()
                    : null,
                exitCode,
                root.TryGetProperty("log", out JsonElement log) && log.ValueKind == JsonValueKind.String
                    ? log.GetString()
                    : null);
        }
        catch (Exception error) when (error is JsonException or IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    /// <summary>The four contract codes, and anything else reported with its number.</summary>
    public static string Describe(int exitCode) => Msiexec.Describe(exitCode);
}

/// <summary>One result the tray still has to show.</summary>
public sealed record PendingReport(UpdateResult Result, string ResultPath, DateTimeOffset WrittenUtc)
{
    public string Description => UpdateResult.Describe(Result.ExitCode);

    public string Summary
    {
        get
        {
            string name = Result.Version is null ? "Update" : "Update " + Result.Version;
            return Result.LogPath is null
                ? $"{name}: {Description} (code {Result.ExitCode})"
                : $"{name}: {Description} (code {Result.ExitCode}, log: {Result.LogPath})";
        }
    }
}

/// <summary>
/// Reports the newest recorded install result exactly once. The record is the path plus the file's
/// last write time, so a re-run of the helper is reported again while the same file is not.
/// </summary>
public sealed class ResultReporter(UpdateStateStore state)
{
    public PendingReport? TakeNewest(string updatesRoot)
    {
        PendingReport? newest = null;
        if (Directory.Exists(updatesRoot))
        {
            foreach (string file in Directory.EnumerateFiles(updatesRoot, "result.json", SearchOption.AllDirectories))
            {
                UpdateResult? result = UpdateResult.Read(file);
                if (result is null)
                {
                    continue;
                }

                DateTimeOffset written = new(File.GetLastWriteTimeUtc(file), TimeSpan.Zero);
                if (newest is null || written > newest.WrittenUtc)
                {
                    newest = new PendingReport(result, Path.GetFullPath(file), written);
                }
            }
        }

        if (newest is null)
        {
            return null;
        }

        string stamp = newest.WrittenUtc.ToString("O", CultureInfo.InvariantCulture);
        UpdateStateDocument document = state.Load();
        if (string.Equals(document.ReportedResultPath, newest.ResultPath, StringComparison.Ordinal)
            && string.Equals(document.ReportedResultWriteUtc, stamp, StringComparison.Ordinal))
        {
            return null;
        }

        state.Save(new UpdateStateDocument
        {
            ReportedResultPath = newest.ResultPath,
            ReportedResultWriteUtc = stamp,
        });
        return newest;
    }
}
