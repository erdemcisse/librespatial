// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
using System.Diagnostics;
using System.Globalization;
using System.Reflection;
using System.Text.Json;
using LibreSpatial.Updater;

namespace LibreSpatial.Updater.Cli;

/// <summary>Everything the command line touches, so a self-test can replace it.</summary>
internal sealed record CliEnvironment(
    HttpClient Http,
    IProcessLauncher Launcher,
    IClock Clock,
    TextWriter Out,
    TextWriter Err)
{
    public static CliEnvironment CreateDefault() => new(
        new HttpClient { Timeout = TimeSpan.FromSeconds(30) },
        new ShellProcessLauncher(),
        new SystemClock(),
        Console.Out,
        Console.Error);
}

/// <summary>
/// The updater as a command line. Every exit code here is part of a contract
/// (docs/DISTRIBUTION.md section 4): 0 success, 3010 restart required,
/// 1602 consent declined, 1223 elevation refused, 1603 anything else.
/// </summary>
internal static class Cli
{
    internal const int UsageError = 2;

    internal static async Task<int> RunAsync(string[] args, CliEnvironment? environment = null)
    {
        var env = environment ?? CliEnvironment.CreateDefault();

        var options = CliOptions.Parse(args);
        if (options.Error is not null)
        {
            env.Err.WriteLine($"osupdate: {options.Error}");
            PrintUsage(env.Out);
            return UsageError;
        }

        if (options.Help)
        {
            PrintUsage(env.Out);
            return 0;
        }

        var current = CurrentVersion();

        if (options.Command == "version")
        {
            env.Out.WriteLine($"osupdate {current}");
            return 0;
        }

        // U6: what a tagged build must prove before its assets are published. Two
        // machine-readable lines, so the release job can compare them with the tag.
        if (options.Command == "stamp")
        {
            env.Out.WriteLine($"version={current}");
            env.Out.WriteLine($"repository={UpdateRepository.FromAssembly() ?? string.Empty}");
            return 0;
        }

        // Both overrides are session values: neither is written to settings.json.
        var store = new UpdaterStore(options.Root, options.Repository);
        var settings = store.LoadSettings();
        if (options.AllowPrerelease)
            settings.AllowPrerelease = true;

        var installer = new UpdateInstaller(store, env.Launcher);

        // The helper never checks the feed: it installs the package it was handed.
        if (options.Command == "apply" && options.HandoffPath is not null)
            return ApplyHandoff(options.HandoffPath, options.RestartPath, installer, env);

        var feed = new ReleaseFeed(env.Http, env.Clock, store);
        var downloader = new PackageDownloader(env.Http, store);
        var result = await feed.GetLatestAsync(current, settings, force: true).ConfigureAwait(false);

        if (options.Command == "check")
        {
            Report(result, options.Json, env.Out);
            return result.Status is UpdateStatus.Available
                or UpdateStatus.UpToDate
                or UpdateStatus.NotModified
                or UpdateStatus.NoRelease
                ? 0
                : 1;
        }

        if (result.Status is UpdateStatus.RateLimited or UpdateStatus.Failed or UpdateStatus.NoRelease)
        {
            Report(result, options.Json, env.Out);
            return 1;
        }

        var release = result.Release;
        if (release is null || !PackageDownloader.Accepts(current, release.Version, options.AllowDowngrade))
        {
            env.Out.WriteLine($"already up to date at {current}");
            return 0;
        }

        var download = await downloader
            .DownloadAsync(release, current, options.AllowDowngrade)
            .ConfigureAwait(false);

        if (options.Command == "download")
        {
            env.Out.WriteLine(download.Ok
                ? $"downloaded {download.MsiPath}"
                : $"download failed: {download.Message}");
            return download.Ok ? 0 : 1;
        }

        if (!download.Ok || download.MsiPath is null)
        {
            env.Err.WriteLine($"osupdate: {download.Message}");
            return 1;
        }

        var logPath = installer.LogPathFor(release.Version);
        env.Out.WriteLine($"installing {release.Version} (log: {logPath})");

        var outcome = installer.Apply(download.MsiPath, logPath);
        var code = Msiexec.ContractExitCode(outcome);
        if (Msiexec.IsSuccess(code))
        {
            env.Out.WriteLine(Msiexec.Describe(code));
            return code;
        }

        env.Err.WriteLine($"osupdate: {Msiexec.Describe(code)}");
        return code;
    }

    /// <summary>
    /// The hand-off helper. The version is the folder the package sits in, so a
    /// package outside <c>updates\&lt;version&gt;\</c> is refused before anything runs.
    /// </summary>
    private static int ApplyHandoff(string msiPath, string? restartPath, UpdateInstaller installer, CliEnvironment env)
    {
        var folder = Path.GetFileName(Path.GetDirectoryName(Path.GetFullPath(msiPath)) ?? "");
        if (!SemVer.TryParse(folder, out var version))
        {
            env.Err.WriteLine(@"osupdate: --handoff needs the package inside updates\<version>\");
            return 1;
        }

        if (!File.Exists(msiPath))
        {
            env.Err.WriteLine($"osupdate: {msiPath} does not exist");
            return 1;
        }

        var result = installer.Handoff(version, msiPath, ConsentRecord.IsRecorded());
        if (result.Message is not null && !Msiexec.IsSuccess(result.ExitCode))
            env.Err.WriteLine($"osupdate: {result.Message}");
        env.Out.WriteLine(Msiexec.Describe(result.ExitCode));

        // The tray is restarted unelevated and only after the result is on disk; a program that
        // will not start must not change the exit code this contract promises.
        if (restartPath is not null && !ApplicationRestart.TryStart(restartPath))
            env.Err.WriteLine($"osupdate: could not start {restartPath} after the install");

        return Msiexec.ContractExitCode(result.ExitCode);
    }

    private static SemVer CurrentVersion()
    {
        var attribute = typeof(ReleaseFeed).Assembly
            .GetCustomAttribute<AssemblyInformationalVersionAttribute>();
        if (attribute is not null && SemVer.TryParse(attribute.InformationalVersion, out var parsed))
            return parsed;

        var version = typeof(ReleaseFeed).Assembly.GetName().Version;
        return version is null
            ? new SemVer(0, 0, 0)
            : new SemVer(version.Major, version.Minor, version.Build < 0 ? 0 : version.Build);
    }

    private static void Report(UpdateCheckResult result, bool asJson, TextWriter output)
    {
        if (!asJson)
        {
            output.WriteLine(result.Message);
            return;
        }

        output.WriteLine(JsonSerializer.Serialize(new
        {
            status = result.Status.ToString(),
            release = result.Release?.Version.ToString(),
            message = result.Message,
            checkedAt = result.CheckedAt.ToString("O", CultureInfo.InvariantCulture),
            retryAfterSeconds = result.RetryAfter?.TotalSeconds,
        }));
    }

    private static void PrintUsage(TextWriter output)
    {
        output.WriteLine("osupdate — update check, download and install");
        output.WriteLine();
        output.WriteLine("  check               ask the feed and compare with this build");
        output.WriteLine("  download            check, then download and verify the package");
        output.WriteLine("  apply               check, download, verify and install (asks for elevation)");
        output.WriteLine("  version             print this build's version");
        output.WriteLine("  stamp               print the version and repository this build carries");
        output.WriteLine();
        output.WriteLine("options");
        output.WriteLine("  --repo OWNER/REPO   feed repository for this run only (never saved)");
        output.WriteLine("  --allow-prerelease  consider pre-releases as well");
        output.WriteLine("  --allow-downgrade   accept a release that is not newer than this build");
        output.WriteLine("  --handoff MSI       install an already downloaded package (helper mode)");
        output.WriteLine("  --restart EXE       with --handoff: start EXE unelevated once the result is written");
        output.WriteLine(@"  --root DIR          use DIR instead of %LOCALAPPDATA%\LibreSpatial");
        output.WriteLine("  --json              machine-readable output");
        output.WriteLine("  -h, --help          this text");
    }
}

internal sealed class CliOptions
{
    private static readonly string[] KnownCommands = { "check", "download", "apply", "version", "stamp" };

    public string Command { get; private set; } = "";
    public string? Repository { get; private set; }
    public string? Root { get; private set; }
    public string? HandoffPath { get; private set; }
    public string? RestartPath { get; private set; }
    public bool AllowPrerelease { get; private set; }
    public bool AllowDowngrade { get; private set; }
    public bool Json { get; private set; }
    public bool Help { get; private set; }
    public string? Error { get; private set; }

    public static CliOptions Parse(string[] args)
    {
        var options = new CliOptions();
        var positional = new List<string>();

        for (var i = 0; i < args.Length; i++)
        {
            var arg = args[i];
            switch (arg)
            {
                case "-h" or "--help":
                    options.Help = true;
                    break;
                case "--json":
                    options.Json = true;
                    break;
                case "--allow-prerelease":
                    options.AllowPrerelease = true;
                    break;
                case "--allow-downgrade":
                    options.AllowDowngrade = true;
                    break;
                case "--repo":
                    if (!TryValue(args, ref i, out var repository))
                    {
                        options.Error = "--repo needs OWNER/REPO";
                        return options;
                    }
                    options.Repository = repository;
                    break;
                case "--root":
                    if (!TryValue(args, ref i, out var root))
                    {
                        options.Error = "--root needs a directory";
                        return options;
                    }
                    options.Root = root;
                    break;
                case "--restart":
                    if (!TryValue(args, ref i, out var restart))
                    {
                        options.Error = "--restart needs an executable path";
                        return options;
                    }
                    options.RestartPath = restart;
                    break;
                case "--handoff":
                    if (!TryValue(args, ref i, out var handoff))
                    {
                        options.Error = "--handoff needs a package path";
                        return options;
                    }
                    options.HandoffPath = handoff;
                    break;
                default:
                    if (arg.StartsWith('-'))
                    {
                        options.Error = $"unknown option {arg}";
                        return options;
                    }
                    positional.Add(arg);
                    break;
            }
        }

        if (options.Help)
            return options;

        if (positional.Count == 0)
        {
            options.Error = "expected one of: check, download, apply, version, stamp";
            return options;
        }

        if (positional.Count > 1)
        {
            options.Error = $"expected one command, got {positional.Count}";
            return options;
        }

        options.Command = positional[0];
        if (Array.IndexOf(KnownCommands, options.Command) < 0)
        {
            options.Error = $"unknown command {options.Command}";
            return options;
        }

        if (options.HandoffPath is not null && options.Command != "apply")
        {
            options.Error = "--handoff is only valid with apply";
            return options;
        }

        if (options.RestartPath is not null && options.HandoffPath is null)
        {
            options.Error = "--restart is only valid with --handoff";
            return options;
        }

        return options;
    }

    private static bool TryValue(string[] args, ref int index, out string value)
    {
        if (index + 1 < args.Length && !args[index + 1].StartsWith('-'))
        {
            value = args[index + 1];
            index++;
            return true;
        }

        value = "";
        return false;
    }
}

/// <summary>
/// Starts a program unelevated - the hand-off helper's way back to the tray. A failure here is
/// reported by the caller and never changes the install result.
/// </summary>
internal static class ApplicationRestart
{
    internal static bool TryStart(string? executablePath)
    {
        if (string.IsNullOrWhiteSpace(executablePath) || !File.Exists(executablePath))
            return false;

        try
        {
            using var process = Process.Start(new ProcessStartInfo(executablePath) { UseShellExecute = true });
            return process is not null;
        }
        catch (Exception error) when (error is System.ComponentModel.Win32Exception or InvalidOperationException or IOException)
        {
            return false;
        }
    }
}
