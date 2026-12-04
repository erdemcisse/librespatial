// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
namespace LibreSpatial.Tray;

using System.Text;
using LibreSpatial.Updater;

/// <summary>
/// The tray's self-test: every check is a contract row from docs/PLATFORM.md 5.1 or the
/// schema rule in the tray skill. Exit code is the number of failures, so
/// <c>dotnet run --project app/LibreSpatial.Tray -c Release -- --selftest</c> is the gate.
/// </summary>
internal static class TraySelfTest
{
    private static int _failures;
    private static int _checks;

    internal static int Run()
    {
        string root = Path.Combine(Path.GetTempPath(), "librespatial-tray-selftest-" + Environment.ProcessId);
        try
        {
            Directory.CreateDirectory(root);
            CheckBytes(root);
            CheckMissingFile(root);
            CheckToggle(root);
            CheckUnparsableFile(root);
            CheckNewerSchemaIsNotOverwritten(root);
            CheckFailedWriteKeepsState(root);
            CheckHelperSelection();
            CheckHelperCopy(root);
            CheckHandoffArguments(root);
            CheckResultParsing(root);
            CheckResultReportedOnce(root);
            CheckMissingRepository(root);
        }
        finally
        {
            try
            {
                Directory.Delete(root, recursive: true);
            }
            catch (IOException)
            {
            }
        }

        Console.WriteLine($"{_checks - _failures}/{_checks} checks passed");
        return _failures;
    }

    private static void CheckBytes(string root)
    {
        string path = Path.Combine(root, "bytes", ConfigDocument.FileName);
        var state = new TrayState(path);
        Expect(state.SetBypass(false), "write default document");
        byte[] bytes = File.ReadAllBytes(path);
        ExpectText("{\"schemaVersion\":1,\"bypass\":false}", Encoding.UTF8.GetString(bytes), "exact contract bytes");
        Expect(bytes[0] == (byte)'{' , "no BOM, first byte is the opening brace");
        Expect(!File.Exists(path + ".tmp"), "temporary file is gone after a successful replace");
    }

    private static void CheckMissingFile(string root)
    {
        string path = Path.Combine(root, "missing", ConfigDocument.FileName);
        var state = new TrayState(path);
        Expect(state.Load(), "missing file is not an error");
        Expect(!state.Bypass, "missing file means processing on");
        Expect(state.LastError is null, "missing file leaves no error");
        Expect(!File.Exists(path), "load never creates the file");
    }

    private static void CheckToggle(string root)
    {
        string path = Path.Combine(root, "toggle", ConfigDocument.FileName);
        var state = new TrayState(path);
        Expect(state.SetBypass(true), "toggle to bypass");
        Expect(state.Bypass, "state follows the write");
        ExpectText("{\"schemaVersion\":1,\"bypass\":true}", File.ReadAllText(path), "bypass true on disk");

        var again = new TrayState(path);
        Expect(again.Load() && again.Bypass, "a new instance reads bypass true");
        Expect(again.SetBypass(false), "toggle back");
        ExpectText("{\"schemaVersion\":1,\"bypass\":false}", File.ReadAllText(path), "bypass false on disk");
    }

    private static void CheckUnparsableFile(string root)
    {
        string directory = Path.Combine(root, "unparsable");
        Directory.CreateDirectory(directory);
        string path = Path.Combine(directory, ConfigDocument.FileName);
        File.WriteAllText(path, "{ not json");
        var state = new TrayState(path);
        Expect(!state.Load(), "unparsable file is reported");
        Expect(state.LastError is not null, "unparsable file sets an error");
        ExpectText("{ not json", File.ReadAllText(path), "unparsable file is not rewritten by load");
        Expect(state.SetBypass(true), "an explicit toggle repairs an unparsable file");
    }

    private static void CheckNewerSchemaIsNotOverwritten(string root)
    {
        string directory = Path.Combine(root, "newer");
        Directory.CreateDirectory(directory);
        string path = Path.Combine(directory, ConfigDocument.FileName);
        const string Newer = "{\"schemaVersion\":2,\"bypass\":true}";
        File.WriteAllText(path, Newer);
        var state = new TrayState(path);
        Expect(!state.Load(), "newer schema is refused on load");
        Expect(!state.SetBypass(false), "newer schema is refused on save");
        ExpectText(Newer, File.ReadAllText(path), "newer schema file is byte-identical after the refusal");
    }

    private static void CheckFailedWriteKeepsState(string root)
    {
        string blocker = Path.Combine(root, "blocked");
        File.WriteAllText(blocker, "not a directory");
        string path = Path.Combine(blocker, ConfigDocument.FileName);
        var state = new TrayState(path);
        Expect(!state.SetBypass(true), "a write that cannot happen is reported");
        Expect(!state.Bypass, "state does not move when the write fails");
        Expect(state.LastError is not null, "failed write sets an error");
    }

    private static void CheckHelperSelection()
    {
        string[] present =
        [
            "LibreSpatialTray.exe",
            "LibreSpatial.Tray.dll",
            "osupdate.exe",
            "osupdate.dll",
            "osupdate.runtimeconfig.json",
            "osupdate.deps.json",
            "osupdate.xml",
            "LibreSpatial.Updater.dll",
            "LibreSpatial.Updater.pdb",
            ConfigDocument.FileName,
        ];

        IReadOnlyList<string> selected = UpdaterHelper.Select(present);
        ExpectText(
            "LibreSpatial.Updater.dll|osupdate.deps.json|osupdate.dll|osupdate.exe|osupdate.runtimeconfig.json",
            string.Join("|", selected),
            "the helper list is the command line, its configuration and the library - nothing else");
    }

    private static void CheckHelperCopy(string root)
    {
        string source = Path.Combine(root, "helper-source");
        Directory.CreateDirectory(source);
        foreach (string name in new[]
                 {
                     "osupdate.exe", "osupdate.dll", "osupdate.runtimeconfig.json", "osupdate.deps.json",
                     "LibreSpatial.Updater.dll", "LibreSpatial.Updater.pdb", "LibreSpatialTray.exe",
                     ConfigDocument.FileName,
                 })
        {
            File.WriteAllText(Path.Combine(source, name), "x");
        }

        string target = Path.Combine(root, "helper-target", "updates", "1.2.3", "helper");
        HelperCopy copy = UpdaterHelper.Copy(source, target);
        Expect(copy.Ok, "the helper copy succeeds");
        ExpectText(
            "LibreSpatial.Updater.dll|osupdate.deps.json|osupdate.dll|osupdate.exe|osupdate.runtimeconfig.json",
            string.Join("|", copy.Copied),
            "the copied set is the helper set");
        Expect(File.Exists(Path.Combine(target, UpdaterHelper.ExecutableName)), "the helper executable is next to the download");
        Expect(!File.Exists(Path.Combine(target, "LibreSpatialTray.exe")), "the tray is never copied into the helper");
        Expect(!File.Exists(Path.Combine(target, ConfigDocument.FileName)), "the configuration is never copied into the helper");

        HelperCopy empty = UpdaterHelper.Copy(Path.Combine(root, "no-helper-here"), Path.Combine(root, "empty", "helper"));
        Expect(!empty.Ok, "a helper that is not there is refused");
        ExpectText(
            UpdaterHelper.ExecutableName,
            string.Join("|", empty.Missing),
            "the missing executable is named");
    }

    private static void CheckHandoffArguments(string root)
    {
        string msi = Path.Combine(root, "updates", "1.2.3", "LibreSpatial-1.2.3-x64.msi");
        ExpectText(
            $"apply --handoff \"{msi}\"",
            UpdaterHelper.Arguments(msi, null),
            "the hand-off argument is quoted and needs no restart target");

        string tray = Path.Combine(root, "LibreSpatialTray.exe");
        ExpectText(
            $"apply --handoff \"{msi}\" --restart \"{tray}\"",
            UpdaterHelper.Arguments(msi, tray),
            "the restart target rides along, unelevated");
    }

    private static void CheckResultParsing(string root)
    {
        string directory = Path.Combine(root, "results");
        Directory.CreateDirectory(directory);

        (int Code, string Text)[] contract =
        [
            (Msiexec.Success, "installed"),
            (Msiexec.SuccessRebootRequired, "installed; restart the machine to finish"),
            (Msiexec.UserCancelled, "the permission prompt was declined"),
            (Msiexec.ElevationRefused, "the elevation prompt was refused"),
            (Msiexec.Failure, "the installer failed with 1603"),
        ];

        foreach ((int code, string text) in contract)
        {
            string path = Path.Combine(directory, "r-" + code + ".json");
            File.WriteAllText(
                path,
                "{\"version\":\"1.2.3\",\"exitCode\":" + code + ",\"log\":\"install.log\"}");
            UpdateResult? result = UpdateResult.Read(path);
            Expect(result is not null && result.ExitCode == code, "result.json carries code " + code);
            ExpectText(text, UpdateResult.Describe(code), "code " + code + " reads as " + text);
        }

        string unknown = Path.Combine(directory, "r-9.json");
        File.WriteAllText(unknown, "{\"version\":\"1.2.3\",\"exitCode\":9}");
        Expect(UpdateResult.Read(unknown)?.ExitCode == 9, "an unknown code is read as itself");

        string broken = Path.Combine(directory, "r-broken.json");
        File.WriteAllText(broken, "{ not json");
        Expect(UpdateResult.Read(broken) is null, "an unparsable result is not a success");

        string noCode = Path.Combine(directory, "r-nocode.json");
        File.WriteAllText(noCode, "{\"version\":\"1.2.3\"}");
        Expect(UpdateResult.Read(noCode) is null, "a result without a code is not a success");
    }

    private static void CheckResultReportedOnce(string root)
    {
        string updates = Path.Combine(root, "reported", "updates");
        string older = Path.Combine(updates, "1.2.3", "result.json");
        string newer = Path.Combine(updates, "1.3.0", "result.json");
        Directory.CreateDirectory(Path.GetDirectoryName(older)!);
        Directory.CreateDirectory(Path.GetDirectoryName(newer)!);
        File.WriteAllText(older, "{\"version\":\"1.2.3\",\"exitCode\":0,\"log\":\"a.log\"}");
        File.WriteAllText(newer, "{\"version\":\"1.3.0\",\"exitCode\":1223,\"log\":\"b.log\"}");

        var written = new DateTime(2026, 12, 4, 10, 0, 0, DateTimeKind.Utc);
        File.SetLastWriteTimeUtc(older, written);
        File.SetLastWriteTimeUtc(newer, written.AddMinutes(1));

        var store = new UpdateStateStore(Path.Combine(root, "reported"));
        PendingReport? first = new ResultReporter(store).TakeNewest(updates);
        Expect(first is not null && first.Result.ExitCode == Msiexec.ElevationRefused, "the newest result is the one reported");
        Expect(
            first is not null && first.Summary.Contains("refused", StringComparison.Ordinal),
            "the report names what the code means");
        Expect(new ResultReporter(store).TakeNewest(updates) is null, "the same file is never reported twice");
        Expect(
            File.ReadAllText(store.StatePath).Contains("\"reportedResultPath\"", StringComparison.Ordinal),
            "state.json records the report in camelCase");

        File.WriteAllText(newer, "{\"version\":\"1.3.0\",\"exitCode\":3010,\"log\":\"b.log\"}");
        File.SetLastWriteTimeUtc(newer, written.AddMinutes(2));
        PendingReport? again = new ResultReporter(store).TakeNewest(updates);
        Expect(again is not null && again.Result.ExitCode == Msiexec.SuccessRebootRequired, "a new write time is a new report");
    }

    private static void CheckMissingRepository(string root)
    {
        var handler = new CountingHandler();
        using var http = new HttpClient(handler);
        var store = new UpdaterStore(Path.Combine(root, "no-repository"));
        var controller = new UpdateController(store, http, repository: () => null);

        UpdateCheckResult result = controller.CheckAsync(force: true).GetAwaiter().GetResult();
        Expect(result.Status == UpdateStatus.Failed, "a build without a repository fails the check");
        Expect(
            result.Message.Contains("-p:UpdateRepository=", StringComparison.Ordinal),
            "the failure names the build property instead of a network error");
        Expect(handler.Calls == 0, "no request is made without a repository");
    }

    private static void Expect(bool condition, string name)
    {
        _checks++;
        if (!condition)
        {
            _failures++;
            Console.WriteLine("FAIL " + name);
        }
    }

    private static void ExpectText(string expected, string actual, string name)
    {
        _checks++;
        if (!string.Equals(expected, actual, StringComparison.Ordinal))
        {
            _failures++;
            Console.WriteLine($"FAIL {name}: expected <{expected}> got <{actual}>");
        }
    }
}
