// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
namespace LibreSpatial.Tray;

using LibreSpatial.Updater;

/// <summary>The files the hand-off helper needs, and what happened when they were copied.</summary>
public sealed record HelperCopy(bool Ok, IReadOnlyList<string> Copied, IReadOnlyList<string> Missing);

/// <summary>
/// The updater command line the tray copies into <c>updates\&lt;version&gt;\helper\</c> and starts.
/// Only the command line and its own managed dependencies are copied - never the tray itself.
/// </summary>
public static class UpdaterHelper
{
    public const string ExecutableName = "osupdate.exe";
    private const string CommandLineAssemblyName = "osupdate.dll";
    private const string LibraryName = "LibreSpatial.Updater.dll";
    private const string LibraryPrefix = "LibreSpatial.Updater.";

    /// <summary>The helper files present next to the tray, in a stable order.</summary>
    public static IReadOnlyList<string> Select(IEnumerable<string> fileNames) =>
        fileNames
            .Where(IsHelperFile)
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .Order(StringComparer.OrdinalIgnoreCase)
            .ToList();

    /// <summary><c>updates\&lt;version&gt;\helper</c>, next to the download it installs.</summary>
    public static string DirectoryFor(UpdaterStore store, SemVer version) =>
        Path.Combine(store.UpdatesDirectory(version), "helper");

    /// <summary>
    /// Copies the helper set. The executable is the one file that must be there; anything else is
    /// copied when present, so a missing symbol file is not a refusal.
    /// </summary>
    public static HelperCopy Copy(string sourceDirectory, string targetDirectory)
    {
        List<string> present = Directory.Exists(sourceDirectory)
            ? Directory.GetFiles(sourceDirectory).Select(Path.GetFileName).OfType<string>().ToList()
            : [];

        IReadOnlyList<string> selected = Select(present);
        Directory.CreateDirectory(targetDirectory);

        var copied = new List<string>();
        foreach (string name in selected)
        {
            File.Copy(Path.Combine(sourceDirectory, name), Path.Combine(targetDirectory, name), overwrite: true);
            copied.Add(name);
        }

        var missing = new List<string>();
        if (!present.Any(name => name.Equals(ExecutableName, StringComparison.OrdinalIgnoreCase)))
        {
            missing.Add(ExecutableName);
        }

        return new HelperCopy(missing.Count == 0, copied, missing);
    }

    /// <summary>The helper invocation, quoted, exactly as the hand-off contract spells it.</summary>
    public static string Arguments(string msiPath, string? restartPath) =>
        restartPath is null
            ? $"apply --handoff \"{msiPath}\""
            : $"apply --handoff \"{msiPath}\" --restart \"{restartPath}\"";

    /// <summary>
    /// The apphost alone cannot run: the command line's own assembly travels with it, so is the
    /// library it shares with the tray. A published single file has no assembly and is fine.
    /// </summary>
    private static bool IsHelperFile(string name) =>
        name.Equals(ExecutableName, StringComparison.OrdinalIgnoreCase)
        || name.Equals(CommandLineAssemblyName, StringComparison.OrdinalIgnoreCase)
        || (name.StartsWith("osupdate.", StringComparison.OrdinalIgnoreCase)
            && name.EndsWith(".json", StringComparison.OrdinalIgnoreCase))
        || name.Equals(LibraryName, StringComparison.OrdinalIgnoreCase)
        || (name.StartsWith(LibraryPrefix, StringComparison.OrdinalIgnoreCase)
            && name.EndsWith(".dll", StringComparison.OrdinalIgnoreCase));
}
