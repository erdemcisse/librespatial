// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
namespace LibreSpatial.Tray;

using System.Diagnostics;
using System.Reflection;
using LibreSpatial.Updater;

/// <summary>Starts the copied helper. No elevation: the helper asks for it itself.</summary>
public interface IHelperLauncher
{
    bool Start(string fileName, string arguments);
}

public sealed class ShellHelperLauncher : IHelperLauncher
{
    public bool Start(string fileName, string arguments)
    {
        try
        {
            var info = new ProcessStartInfo(fileName, arguments)
            {
                UseShellExecute = true,
                WorkingDirectory = Path.GetDirectoryName(fileName) ?? AppContext.BaseDirectory,
            };
            using var process = Process.Start(info);
            return process is not null;
        }
        catch (Exception error) when (error is System.ComponentModel.Win32Exception or InvalidOperationException or IOException)
        {
            return false;
        }
    }
}

/// <summary>What the tray did with an offered update.</summary>
public sealed record HandoffAttempt(bool Started, string Message);

/// <summary>
/// The tray's update path without any UI: check the feed, download and verify, copy the helper,
/// start it unelevated. The form only shows what this returns, so every rule here is testable
/// without a desktop.
/// </summary>
public sealed class UpdateController
{
    private readonly UpdaterStore _store;
    private readonly HttpClient _http;
    private readonly IClock _clock;
    private readonly Func<string?> _repository;
    private readonly IHelperLauncher _launcher;
    private readonly string _helperSource;
    private readonly string? _restartExecutable;

    public UpdateController(
        UpdaterStore store,
        HttpClient http,
        IClock? clock = null,
        Func<string?>? repository = null,
        IHelperLauncher? launcher = null,
        string? helperSourceDirectory = null,
        string? restartExecutable = null)
    {
        _store = store;
        _http = http;
        _clock = clock ?? new SystemClock();
        _repository = repository ?? (() => store.RepositoryOverride ?? UpdateRepository.FromAssembly());
        _launcher = launcher ?? new ShellHelperLauncher();
        _helperSource = helperSourceDirectory ?? AppContext.BaseDirectory;
        _restartExecutable = restartExecutable;
        CurrentVersion = ReadVersion();
    }

    public SemVer CurrentVersion { get; }

    /// <summary>
    /// Asks the same question the feed will ask. A build assembled without a repository fails with
    /// the build-time message here, before a socket is opened.
    /// </summary>
    public async Task<UpdateCheckResult> CheckAsync(bool force, CancellationToken cancellationToken = default)
    {
        if (string.IsNullOrWhiteSpace(_repository()))
        {
            return UpdateCheckResult.Failure(
                "this build carries no update repository; rebuild with -p:UpdateRepository=OWNER/REPO",
                _clock.UtcNow);
        }

        var settings = _store.LoadSettings();
        var feed = new ReleaseFeed(_http, _clock, _store);
        return await feed.GetLatestAsync(CurrentVersion, settings, null, force, cancellationToken)
            .ConfigureAwait(false);
    }

    /// <summary>Download and verify, then start the copied helper and let it install.</summary>
    public async Task<HandoffAttempt> DownloadAndHandOffAsync(
        ReleaseInfo release, CancellationToken cancellationToken = default)
    {
        var download = await new PackageDownloader(_http, _store)
            .DownloadAsync(release, CurrentVersion, false, cancellationToken)
            .ConfigureAwait(false);

        if (!download.Ok || download.MsiPath is null)
        {
            return new HandoffAttempt(false, download.Message);
        }

        string helperDirectory = UpdaterHelper.DirectoryFor(_store, release.Version);
        HelperCopy copy = UpdaterHelper.Copy(_helperSource, helperDirectory);
        if (!copy.Ok)
        {
            return new HandoffAttempt(
                false, "the updater helper is missing next to the tray: " + string.Join(", ", copy.Missing));
        }

        string executable = Path.Combine(helperDirectory, UpdaterHelper.ExecutableName);
        string arguments = UpdaterHelper.Arguments(download.MsiPath, _restartExecutable);
        return _launcher.Start(executable, arguments)
            ? new HandoffAttempt(true, "the update is installing; this window will close")
            : new HandoffAttempt(false, "the updater helper did not start");
    }

    private static SemVer ReadVersion()
    {
        var attribute = typeof(UpdateController).Assembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>();
        if (attribute is not null && SemVer.TryParse(attribute.InformationalVersion, out SemVer parsed))
        {
            return parsed;
        }

        Version? version = typeof(UpdateController).Assembly.GetName().Version;
        return version is null
            ? new SemVer(0, 0, 0)
            : new SemVer(version.Major, version.Minor, version.Build < 0 ? 0 : version.Build);
    }
}
