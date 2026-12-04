// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
using System.Reflection;

namespace LibreSpatial.Updater;

/// <summary>
/// The feed repository is a build-time value: the release job stamps
/// <c>-p:UpdateRepository=OWNER/REPO</c> into this assembly, so a shipped build and
/// a test build differ only in that string. Nothing hard-codes it, and
/// <c>settings.json</c> never carries it (docs/DISTRIBUTION.md, D4).
/// </summary>
public static class UpdateRepository
{
    public const string MetadataKey = "UpdateRepository";

    /// <summary>The repository stamped into this build, or null when it carries none.</summary>
    public static string? FromAssembly() => Normalize(Stamped());

    /// <summary>Accept only <c>OWNER/REPO</c>; anything else is a configuration error.</summary>
    public static string? Normalize(string? value)
    {
        if (string.IsNullOrWhiteSpace(value))
            return null;

        var trimmed = value.Trim().Trim('/');
        var parts = trimmed.Split('/');
        if (parts.Length != 2)
            return null;
        if (string.IsNullOrWhiteSpace(parts[0]) || string.IsNullOrWhiteSpace(parts[1]))
            return null;

        return parts[0] + "/" + parts[1];
    }

    private static string? Stamped() =>
        typeof(ReleaseFeed).Assembly
            .GetCustomAttributes<AssemblyMetadataAttribute>()
            .FirstOrDefault(attribute => attribute.Key == MetadataKey)
            ?.Value;
}
