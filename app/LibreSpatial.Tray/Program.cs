// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
namespace LibreSpatial.Tray;

using LibreSpatial.Updater;

internal static class Program
{
    /// <summary>The configuration the installer writes; a documented path, not a guess.</summary>
    internal static string DefaultConfigPath() =>
        Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData),
            "LibreSpatial",
            "config",
            ConfigDocument.FileName);

    [STAThread]
    private static void Main(string[] args)
    {
        if (args.Contains("--selftest", StringComparer.Ordinal))
        {
            Environment.ExitCode = TraySelfTest.Run();
            return;
        }

        ApplicationConfiguration.Initialize();
        string configPath = args.FirstOrDefault(argument => !argument.StartsWith('-')) ?? DefaultConfigPath();

        var state = new TrayState(configPath);
        state.Load();

        var store = new UpdaterStore();
        using var http = new HttpClient { Timeout = TimeSpan.FromSeconds(30) };
        http.DefaultRequestHeaders.UserAgent.ParseAdd("LibreSpatial-Tray");

        var updates = new UpdateController(store, http, restartExecutable: Application.ExecutablePath);
        var reporter = new ResultReporter(new UpdateStateStore(store.Root));

        using var form = new TrayForm(state, updates, reporter, Path.Combine(store.Root, "updates"));
        Application.Run(form);
    }
}
