// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

namespace LibreSpatial.Updater;

/// <summary>SHA-256 helpers: asset digests and the published SHA256SUMS.txt.</summary>
public static partial class Sha
{
    public const string SumsAssetName = "SHA256SUMS.txt";

    [GeneratedRegex("^[0-9a-f]{64}$")]
    private static partial Regex HexOnly();

    [GeneratedRegex(@"^(?<hex>[0-9a-fA-F]{64})\s+\*?(?<name>.+?)\s*$")]
    private static partial Regex SumLine();

    public static string OfFile(string path)
    {
        using var stream = File.OpenRead(path);
        return Convert.ToHexString(SHA256.HashData(stream)).ToLowerInvariant();
    }

    public static string OfBytes(byte[] bytes) =>
        Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();

    /// <summary>True when <paramref name="actual"/> is the digest we expected.</summary>
    public static bool Matches(string expected, string actual) =>
        expected.Length == 64
        && HexOnly().IsMatch(expected)
        && string.Equals(expected, actual, StringComparison.OrdinalIgnoreCase);

    /// <summary>
    /// Parse <c>sha256sum</c> output. Malformed lines are skipped rather than
    /// fatal. The published sums file — or the digest the release feed reports for
    /// the asset — is the check the updater enforces before anything runs; the
    /// per-asset <c>.msi.sha256</c> file is published for a human to check a
    /// download by hand, and no code reads it.
    /// </summary>
    public static Dictionary<string, string> ParseSums(string text)
    {
        var sums = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var raw in text.Split('\n'))
        {
            var line = raw.Trim().TrimEnd('\r');
            if (line.Length == 0 || line.StartsWith('#'))
                continue;
            var m = SumLine().Match(line);
            if (!m.Success)
                continue;
            var name = m.Groups["name"].Value.Trim();
            if (name.Length == 0)
                continue;
            sums[name] = m.Groups["hex"].Value.ToLowerInvariant();
        }
        return sums;
    }

    public static string FormatSums(IEnumerable<(string Name, string Hex)> entries)
    {
        var sb = new StringBuilder();
        foreach (var (name, hex) in entries)
            sb.Append(hex.ToLowerInvariant()).Append("  ").Append(name).Append('\n');
        return sb.ToString();
    }
}
