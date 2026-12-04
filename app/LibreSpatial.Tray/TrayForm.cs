// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
namespace LibreSpatial.Tray;

using System.Diagnostics;
using LibreSpatial.Updater;

/// <summary>
/// The tray window: an icon, a menu, and the update path. Every decision the update path makes
/// lives in <see cref="UpdateController"/> and <see cref="ResultReporter"/>; this class only
/// shows their answers, so a failure is a message and never an exception out of the form.
/// </summary>
public sealed class TrayForm : Form
{
    private const int BalloonTimeoutMs = 5000;

    private readonly TrayState _state;
    private readonly UpdateController? _updates;
    private readonly ResultReporter? _reporter;
    private readonly string? _updatesRoot;
    private readonly NotifyIcon _icon;
    private readonly ToolStripMenuItem _statusItem;
    private readonly ToolStripMenuItem _updateItem;
    private readonly ToolStripMenuItem _checkItem;
    private readonly ToolStripMenuItem _bypassItem;
    private bool _checking;

    public TrayForm(
        TrayState state,
        UpdateController? updates = null,
        ResultReporter? reporter = null,
        string? updatesRoot = null)
    {
        _state = state;
        _updates = updates;
        _reporter = reporter;
        _updatesRoot = updatesRoot;

        _statusItem = new ToolStripMenuItem { Enabled = false };
        _updateItem = new ToolStripMenuItem("Updates: not checked") { Enabled = false };
        _checkItem = new ToolStripMenuItem("Check for updates...");
        _checkItem.Click += (_, _) => _ = CheckForUpdatesAsync();
        _bypassItem = new ToolStripMenuItem("Bypass processing");
        _bypassItem.Click += (_, _) => ToggleBypass();

        var folder = new ToolStripMenuItem("Open configuration folder");
        folder.Click += (_, _) => OpenConfigFolder();
        var exit = new ToolStripMenuItem("Exit");
        exit.Click += (_, _) => Close();

        var menu = new ContextMenuStrip();
        menu.Items.Add(_statusItem);
        menu.Items.Add(new ToolStripSeparator());
        menu.Items.Add(_checkItem);
        menu.Items.Add(_updateItem);
        menu.Items.Add(new ToolStripSeparator());
        menu.Items.Add(_bypassItem);
        menu.Items.Add(folder);
        menu.Items.Add(new ToolStripSeparator());
        menu.Items.Add(exit);

        _icon = new NotifyIcon
        {
            Icon = SystemIcons.Application,
            Text = "LibreSpatial",
            Visible = true,
            ContextMenuStrip = menu,
        };
        _icon.DoubleClick += (_, _) => ToggleBypass();

        Text = "LibreSpatial";
        ShowInTaskbar = false;
        WindowState = FormWindowState.Minimized;
        Opacity = 0;
        Show();
        Hide();

        UpdateDisplay();
        ReportPendingResult();
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            _icon.Visible = false;
            _icon.Dispose();
        }

        base.Dispose(disposing);
    }

    /// <summary>The install result left by the helper, shown once per file.</summary>
    private void ReportPendingResult()
    {
        if (_reporter is null || _updatesRoot is null)
        {
            return;
        }

        try
        {
            PendingReport? pending = _reporter.TakeNewest(_updatesRoot);
            if (pending is null)
            {
                return;
            }

            _updateItem.Text = "Updates: " + pending.Description;
            _icon.ShowBalloonTip(BalloonTimeoutMs, "LibreSpatial", pending.Summary, ToolTipIcon.Info);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            _updateItem.Text = "Updates: the last result could not be read (" + error.Message + ")";
        }
    }

    private async Task CheckForUpdatesAsync()
    {
        if (_updates is null || _checking)
        {
            if (_updates is null)
            {
                _updateItem.Text = "Updates: this build has no updater";
            }

            return;
        }

        _checking = true;
        _checkItem.Enabled = false;
        _updateItem.Text = "Updates: checking...";

        UpdateCheckResult result;
        try
        {
            result = await Task.Run(() => _updates.CheckAsync(force: true)).ConfigureAwait(true);
        }
        catch (Exception error)
        {
            result = UpdateCheckResult.Failure("the update check failed: " + error.Message, DateTimeOffset.UtcNow);
        }
        finally
        {
            _checking = false;
            _checkItem.Enabled = true;
        }

        try
        {
            await OfferAsync(result).ConfigureAwait(true);
        }
        catch (Exception error)
        {
            _updateItem.Text = "Updates: the update could not be started";
            _icon.ShowBalloonTip(BalloonTimeoutMs, "LibreSpatial", error.Message, ToolTipIcon.Error);
        }
    }

    private async Task OfferAsync(UpdateCheckResult result)
    {
        SemVer current = _updates!.CurrentVersion;

        if (result.Release is not null && PackageDownloader.Accepts(current, result.Release.Version))
        {
            _updateItem.Text = $"Updates: {result.Release.Version} is available";
            _icon.ShowBalloonTip(
                BalloonTimeoutMs,
                "LibreSpatial",
                $"{result.Release.Version} is available; right-click the tray icon to install it.",
                ToolTipIcon.Info);

            string question = $"Install LibreSpatial {result.Release.Version} now?"
                + "\n\nThe audio stops for about two seconds while the service restarts.";
            if (MessageBox.Show(this, question, "LibreSpatial update", MessageBoxButtons.OKCancel, MessageBoxIcon.Question)
                != DialogResult.OK)
            {
                return;
            }

            _updateItem.Text = "Updates: downloading...";
            HandoffAttempt attempt = await Task.Run(() => _updates.DownloadAndHandOffAsync(result.Release))
                .ConfigureAwait(true);
            if (!attempt.Started)
            {
                _updateItem.Text = "Updates: the hand-off failed";
                _icon.ShowBalloonTip(BalloonTimeoutMs, "LibreSpatial", attempt.Message, ToolTipIcon.Error);
                return;
            }

            _icon.ShowBalloonTip(BalloonTimeoutMs, "LibreSpatial", attempt.Message, ToolTipIcon.Info);
            Close();
            Application.Exit();
            return;
        }

        (string text, ToolTipIcon kind) = result.Status switch
        {
            UpdateStatus.UpToDate or UpdateStatus.NotModified => ($"Updates: up to date ({current})", ToolTipIcon.Info),
            UpdateStatus.NoRelease => ("Updates: the feed reports no release yet", ToolTipIcon.Warning),
            UpdateStatus.RateLimited => (
                $"Updates: the feed asked to wait until {result.CheckedAt + (result.RetryAfter ?? TimeSpan.Zero):u}",
                ToolTipIcon.Warning),
            _ => ("Updates: " + result.Message, ToolTipIcon.Error),
        };

        _updateItem.Text = text;
        _icon.ShowBalloonTip(BalloonTimeoutMs, "LibreSpatial", text, kind);
    }

    private void ToggleBypass()
    {
        _state.SetBypass(!_state.Bypass);
        UpdateDisplay();
    }

    private void OpenConfigFolder()
    {
        string? directory = Path.GetDirectoryName(_state.ConfigPath);
        if (directory is null || !Directory.Exists(directory))
        {
            return;
        }

        try
        {
            using var process = Process.Start(new ProcessStartInfo(directory) { UseShellExecute = true });
        }
        catch (Exception error) when (error is System.ComponentModel.Win32Exception or InvalidOperationException or IOException)
        {
            _statusItem.Text = "Status: could not open " + directory;
        }
    }

    private void UpdateDisplay()
    {
        _bypassItem.Checked = _state.Bypass;
        _statusItem.Text = _state.LastError is null
            ? "Status: " + (_state.Bypass ? "bypassed" : "processing")
            : "Status: " + _state.LastError;
        _icon.Text = _state.Bypass ? "LibreSpatial - bypassed" : "LibreSpatial - processing";

        if (_state.LastError is not null)
        {
            _icon.ShowBalloonTip(BalloonTimeoutMs, "LibreSpatial", _state.LastError, ToolTipIcon.Error);
        }
    }
}
