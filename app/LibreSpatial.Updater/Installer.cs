// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
using System.Diagnostics;
using System.Text;
using System.Text.Json;

namespace LibreSpatial.Updater;

public sealed record ProcessOutcome(bool Started, int ExitCode, string? Error)
{
    public bool Succeeded => Started && (ExitCode is 0 or Msiexec.SuccessRebootRequired);
    public bool RestartRequired => Started && ExitCode == Msiexec.SuccessRebootRequired;
}

public interface IProcessLauncher
{
    ProcessOutcome Start(string fileName, string arguments, bool elevate);
}

/// <summary>Starts a process, optionally behind a platform elevation prompt.</summary>
public sealed class ShellProcessLauncher : IProcessLauncher
{
    public static readonly TimeSpan DefaultTimeout = TimeSpan.FromMinutes(15);

    public ProcessOutcome Start(string fileName, string arguments, bool elevate)
    {
        var info = new ProcessStartInfo(fileName, arguments)
        {
            UseShellExecute = true,
            Verb = elevate ? "runas" : null,
            CreateNoWindow = false,
        };

        try
        {
            using var process = Process.Start(info);
            if (process is null)
                return new ProcessOutcome(false, Msiexec.Failure, "the installer did not start");

            if (!process.WaitForExit((int)DefaultTimeout.TotalMilliseconds))
                return new ProcessOutcome(false, Msiexec.Failure,
                    $"the installer did not finish within {DefaultTimeout.TotalMinutes:0} min");

            return new ProcessOutcome(true, process.ExitCode, null);
        }
        catch (System.ComponentModel.Win32Exception ex) when (ex.NativeErrorCode == Msiexec.ElevationRefused)
        {
            // The prompt was dismissed before anything ran: that is not a decline.
            return new ProcessOutcome(false, Msiexec.ElevationRefused, "the elevation prompt was refused");
        }
        catch (Exception ex) when (ex is System.ComponentModel.Win32Exception or InvalidOperationException)
        {
            return new ProcessOutcome(false, Msiexec.Failure, ex.Message);
        }
    }
}

public static class Msiexec
{
    public const int Success = 0;
    public const int ElevationRefused = 1223;
    public const int UserCancelled = 1602;
    public const int Failure = 1603;
    public const int SuccessRebootRequired = 3010;

    /// <summary>Passive install with a verbose log; the MSI restarts the audio service itself.</summary>
    public static string CommandLine(string msiPath, string logPath, bool acceptUnsigned = false)
    {
        var consent = acceptUnsigned ? " ACCEPT_UNSIGNED=1" : "";
        return $"/i \"{msiPath}\" /passive /norestart{consent} /l*v \"{logPath}\"";
    }

    public static bool IsSuccess(int exitCode) => exitCode is Success or SuccessRebootRequired;

    /// <summary>The exit code the hand-off contract allows; everything else is a failure.</summary>
    public static int ContractExitCode(int exitCode) => exitCode switch
    {
        Success or SuccessRebootRequired or UserCancelled or ElevationRefused => exitCode,
        _ => Failure,
    };

    public static int ContractExitCode(ProcessOutcome outcome) => ContractExitCode(outcome.ExitCode);

    public static string Describe(int exitCode) => exitCode switch
    {
        Success => "installed",
        SuccessRebootRequired => "installed; restart the machine to finish",
        UserCancelled => "the permission prompt was declined",
        ElevationRefused => "the elevation prompt was refused",
        _ => $"the installer failed with {exitCode}",
    };
}

/// <summary>What the hand-off helper leaves behind next to the download.</summary>
public sealed record HandoffResult(SemVer Version, int ExitCode, string LogPath, string? Message = null)
{
    public bool RestartRequired => ExitCode == Msiexec.SuccessRebootRequired;

    /// <summary>Exactly the three fields the tray reads: version, exitCode, log.</summary>
    public string ToJson() =>
        JsonSerializer.Serialize(new { version = Version.ToString(), exitCode = ExitCode, log = LogPath });
}

/// <summary>Applies a downloaded package through the platform installer, elevated.</summary>
public sealed class UpdateInstaller
{
    private static readonly UTF8Encoding Utf8NoBom = new(encoderShouldEmitUTF8Identifier: false);

    private readonly UpdaterStore _store;
    private readonly IProcessLauncher _launcher;

    public UpdateInstaller(UpdaterStore store, IProcessLauncher? launcher = null)
    {
        _store = store;
        _launcher = launcher ?? new ShellProcessLauncher();
    }

    /// <summary>The verbose install log, inside the version's own download folder.</summary>
    public string LogPathFor(SemVer version) => Path.Combine(_store.UpdatesDirectory(version), "install.log");

    /// <summary>Where the hand-off helper records its outcome.</summary>
    public string ResultPathFor(SemVer version) => Path.Combine(_store.UpdatesDirectory(version), "result.json");

    /// <summary>Foreground install: runs the installer and reports its outcome.</summary>
    public ProcessOutcome Apply(string msiPath, string logPath)
    {
        var logDirectory = Path.GetDirectoryName(logPath);
        if (!string.IsNullOrEmpty(logDirectory))
            Directory.CreateDirectory(logDirectory);

        var outcome = _launcher.Start(
            "msiexec.exe", Msiexec.CommandLine(msiPath, logPath, ConsentRecord.IsRecorded()), elevate: true);

        return outcome.Started ? outcome : outcome with { Error = Msiexec.Describe(outcome.ExitCode) };
    }

    /// <summary>
    /// The hand-off helper: one installer run, then result.json next to the download.
    /// The package must sit in its own <c>updates\&lt;version&gt;</c> folder and carry the
    /// SHA-256 the download verified; the bytes are re-hashed through a read-only handle
    /// that stays open until msiexec exits (review U5). A refused elevation leaves no
    /// install log — the installer never ran.
    /// </summary>
    public HandoffResult Handoff(SemVer version, string msiPath, bool consentRecorded)
    {
        var logPath = LogPathFor(version);
        var versionDirectory = Path.GetFullPath(_store.UpdatesDirectory(version));
        Directory.CreateDirectory(versionDirectory);

        var package = Path.GetFullPath(msiPath);
        if (!string.Equals(Path.GetDirectoryName(package), versionDirectory, StringComparison.OrdinalIgnoreCase))
            return Refuse(version, logPath, "the package is not inside the updates folder for " + version);

        if (!PackageIntegrity.TryOpenVerified(package, out var held, out var error) || held is null)
            return Refuse(version, logPath, error ?? "the package could not be verified");

        using (held)
        {
            var outcome = _launcher.Start(
                "msiexec.exe", Msiexec.CommandLine(package, logPath, consentRecorded), elevate: true);

            var result = new HandoffResult(version, Msiexec.ContractExitCode(outcome), logPath);
            WriteResult(result);
            return result;
        }
    }

    private HandoffResult Refuse(SemVer version, string logPath, string message)
    {
        var result = new HandoffResult(version, Msiexec.Failure, logPath, message);
        WriteResult(result);
        return result;
    }

    private void WriteResult(HandoffResult result)
    {
        var path = ResultPathFor(result.Version);
        var temp = path + ".tmp";
        File.WriteAllText(temp, result.ToJson(), Utf8NoBom);
        File.Move(temp, path, overwrite: true);
    }
}
