// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
using System.Net;
using System.Text;
using System.Text.Json;
using LibreSpatial.Updater;
using LibreSpatial.Updater.Cli;
using LibreSpatial.Updater.Tests;

// Dependency-free self-test runner: no NuGet, no test framework, works offline.
//   dotnet run --project app/LibreSpatial.Updater.Tests -c Release -- --selftest

var checks = new List<(string Name, Func<Task> Run)>();
var root = NewRoot();

// ---------------------------------------------------------------- semver
checks.Add(("semver parses a tag with a v prefix", () =>
{
    Assert(SemVer.TryParse("v1.2.3", out var v), "v1.2.3 did not parse");
    AssertEq("1.2.3", v.ToString());
    return Done();
}));

checks.Add(("semver orders numerically, not lexically", () =>
{
    Assert(SemVer.Parse("1.2.3") < SemVer.Parse("1.10.0"), "1.2.3 must be below 1.10.0");
    Assert(SemVer.Parse("1.9.9") < SemVer.Parse("2.0.0"), "major must dominate");
    return Done();
}));

checks.Add(("semver: a release beats its own prerelease", () =>
{
    Assert(SemVer.Parse("1.0.0-rc.1") < SemVer.Parse("1.0.0"), "prerelease must sort lower");
    Assert(SemVer.Parse("1.0.0-beta.2") < SemVer.Parse("1.0.0-rc.1"), "beta < rc");
    return Done();
}));

checks.Add(("semver: numeric prerelease identifiers compare as numbers", () =>
{
    Assert(SemVer.Parse("1.0.0-beta.9") < SemVer.Parse("1.0.0-beta.10"), "beta.9 must precede beta.10");
    Assert(SemVer.Parse("1.0.0-alpha") < SemVer.Parse("1.0.0-beta"), "alpha < beta");
    return Done();
}));

checks.Add(("semver rejects malformed input", () =>
{
    foreach (var bad in new[] { "", "abc", "1.2.x", "1.2.3.4", "v" })
        Assert(!SemVer.TryParse(bad, out _), $"'{bad}' should not parse");
    return Done();
}));

// ---------------------------------------------------------------- digests
checks.Add(("SHA256SUMS parsing ignores junk and round-trips", () =>
{
    var hexA = new string('a', 64);
    var hexB = new string('b', 64);
    var text = $"# generated\n{hexA}  LibreSpatial-0.2.0-x64.msi\nnot a line\n{hexB} *other.zip\n";
    var sums = Sha.ParseSums(text);
    AssertEq("2", sums.Count.ToString());
    AssertEq(hexA, sums["LibreSpatial-0.2.0-x64.msi"]);
    AssertEq(hexB, sums["other.zip"]);
    var again = Sha.ParseSums(Sha.FormatSums([
        ("LibreSpatial-0.2.0-x64.msi", hexA),
        ("other.zip", hexB),
    ]));
    AssertEq(hexA, again["LibreSpatial-0.2.0-x64.msi"]);
    return Done();
}));

checks.Add(("digest comparison is exact and case-insensitive only in case", () =>
{
    var hex = Sha.OfBytes(Encoding.UTF8.GetBytes("open-sounds"));
    Assert(Sha.Matches(hex, hex.ToUpperInvariant()), "case must not matter");
    Assert(!Sha.Matches(hex, new string('0', 64)), "a different digest must not match");
    Assert(!Sha.Matches("zz", hex), "a malformed digest must not match");
    return Done();
}));

// ---------------------------------------------------------------- feed
checks.Add(("feed: newer release is offered", () => WithServer(async (server, store, clock) =>
{
    server.RespondJson(ReleaseJson(server, "v0.2.0", new string('a', 64), 1234), "\"etag-1\"");
    using var http = Client(server);
    var feed = new ReleaseFeed(http, clock, store);
    var result = await feed.GetLatestAsync(SemVer.Parse("0.1.0"));
    AssertEq(UpdateStatus.Available.ToString(), result.Status.ToString());
    AssertEq("0.2.0", result.Release!.Version.ToString());
})));

checks.Add(("feed: same version is up to date", () => WithServer(async (server, store, clock) =>
{
    server.RespondJson(ReleaseJson(server, "v0.2.0", new string('a', 64), 1234));
    using var http = Client(server);
    var feed = new ReleaseFeed(http, clock, store);
    var result = await feed.GetLatestAsync(SemVer.Parse("0.2.0"));
    AssertEq(UpdateStatus.UpToDate.ToString(), result.Status.ToString());
})));

checks.Add(("feed: a fresh cache is served without a second request", () => WithServer(async (server, store, clock) =>
{
    server.RespondJson(ReleaseJson(server, "v0.2.0", new string('a', 64), 1234), "\"etag-1\"");
    using var http = Client(server);
    var feed = new ReleaseFeed(http, clock, store);
    await feed.GetLatestAsync(SemVer.Parse("0.1.0"));
    var second = await feed.GetLatestAsync(SemVer.Parse("0.1.0"));
    AssertEq("1", server.Requests.ToString());
    AssertEq(UpdateStatus.NotModified.ToString(), second.Status.ToString());
})));

checks.Add(("feed: a forced check revalidates with If-None-Match and accepts 304", () => WithServer(async (server, store, clock) =>
{
    server.RespondJson(ReleaseJson(server, "v0.2.0", new string('a', 64), 1234), "\"etag-1\"");
    server.Respond(304, "");
    using var http = Client(server);
    var feed = new ReleaseFeed(http, clock, store);
    await feed.GetLatestAsync(SemVer.Parse("0.1.0"));
    var second = await feed.GetLatestAsync(SemVer.Parse("0.1.0"), force: true);
    AssertEq(UpdateStatus.NotModified.ToString(), second.Status.ToString());
    Assert(server.LastRequest.Contains("If-None-Match", StringComparison.OrdinalIgnoreCase), "no If-None-Match sent");
}))) ;

checks.Add(("feed: 403 becomes RateLimited with a retry hint", () => WithServer(async (server, store, clock) =>
{
    var reset = clock.UtcNow.AddMinutes(10).ToUnixTimeSeconds().ToString();
    server.Respond(403, "{\"message\":\"rate limit\"}", ("X-RateLimit-Reset", reset));
    using var http = Client(server);
    var feed = new ReleaseFeed(http, clock, store);
    var result = await feed.GetLatestAsync(SemVer.Parse("0.1.0"));
    AssertEq(UpdateStatus.RateLimited.ToString(), result.Status.ToString());
    Assert(result.RetryAfter is { TotalMinutes: > 9 and < 11 }, $"retry hint was {result.RetryAfter}");
})));

checks.Add(("feed: 404 means no published release, not an error", () => WithServer(async (server, store, clock) =>
{
    server.Respond(404, "{\"message\":\"Not Found\"}");
    using var http = Client(server);
    var feed = new ReleaseFeed(http, clock, store);
    var result = await feed.GetLatestAsync(SemVer.Parse("0.1.0"));
    AssertEq(UpdateStatus.NoRelease.ToString(), result.Status.ToString());
})));

checks.Add(("feed: a prerelease is skipped when prereleases are off", () => WithServer(async (server, store, clock) =>
{
    var list = "[" + ReleaseJson(server, "v0.3.0-beta.1", new string('b', 64), 10, prerelease: true)
               + "," + ReleaseJson(server, "v0.2.0", new string('a', 64), 20) + "]";
    server.RespondJson(list);
    using var http = Client(server);
    var feed = new ReleaseFeed(http, clock, store);
    var result = await feed.GetLatestAsync(SemVer.Parse("0.1.0"));
    AssertEq("0.2.0", result.Release!.Version.ToString());
}))) ;

// ---------------------------------------------------------------- download
checks.Add(("download: sums are verified before the file is kept", () => WithServer(async (server, store, clock) =>
{
    var bytes = Encoding.UTF8.GetBytes("pretend-msi");
    var hex = Sha.OfBytes(bytes);
    var name = "LibreSpatial-0.2.0-x64.msi";
    server.Respond(200, Sha.FormatSums([(name, hex)]));
    server.Respond(200, Encoding.UTF8.GetString(bytes));

    using var http = Client(server);
    var downloader = new PackageDownloader(http, store);
    var result = await downloader.DownloadAsync(Release(server, "v0.2.0", name, hex, bytes.Length), SemVer.Parse("0.1.0"));

    Assert(result.Ok, result.Message);
    Assert(result.MsiPath is not null && File.Exists(result.MsiPath), "MSI missing after a good download");
    AssertEq(hex, Sha.OfFile(result.MsiPath!));
    var digestFile = result.MsiPath + ".sha256";
    Assert(File.Exists(digestFile), "the verified digest must sit beside the package for the later hand-off");
    Assert(File.ReadAllText(digestFile).Contains(hex, StringComparison.OrdinalIgnoreCase), File.ReadAllText(digestFile));
})));

checks.Add(("download: a hash mismatch is deleted, not warned about", () => WithServer(async (server, store, clock) =>
{
    var bytes = Encoding.UTF8.GetBytes("tampered-msi");
    var name = "LibreSpatial-0.2.0-x64.msi";
    var wrong = new string('c', 64);
    server.Respond(200, Sha.FormatSums([(name, wrong)]));
    server.Respond(200, Encoding.UTF8.GetString(bytes));

    using var http = Client(server);
    var downloader = new PackageDownloader(http, store);
    var result = await downloader.DownloadAsync(Release(server, "v0.2.0", name, wrong, bytes.Length), SemVer.Parse("0.1.0"));

    Assert(!result.Ok, "a bad digest must fail");
    AssertEq(wrong, result.Expected ?? "");
    Assert(result.Actual is not null && result.Actual != wrong, "actual digest not reported");
    var target = Path.Combine(store.UpdatesDirectory(SemVer.Parse("0.2.0")), name);
    Assert(!File.Exists(target), "the tampered file must be gone");
    Assert(!File.Exists(target + ".part"), "the partial file must be gone");
})));

checks.Add(("download: no published digest means no download", () => WithServer(async (server, store, clock) =>
{
    using var http = Client(server);
    var downloader = new PackageDownloader(http, store);
    var name = "LibreSpatial-0.2.0-x64.msi";
    var release = new ReleaseInfo("v0.2.0", SemVer.Parse("0.2.0"), "x", "", null, false,
        [new ReleaseAsset(name, server.BaseUrl + "/" + name, 10, null)]);
    var result = await downloader.DownloadAsync(release, SemVer.Parse("0.1.0"));
    Assert(!result.Ok, "an unverified download must fail");
    Assert(result.Message.Contains("no SHA-256", StringComparison.OrdinalIgnoreCase), result.Message);
})));

// ---------------------------------------------------------------- install
checks.Add(("msiexec: the command line is quoted and passive", () =>
{
    var line = Msiexec.CommandLine(@"C:\Program Files\x\a.msi", @"C:\Logs\install.log", acceptUnsigned: false);
    Assert(line.StartsWith("/i \"C:\\Program Files\\x\\a.msi\"", StringComparison.Ordinal), line);
    Assert(line.Contains("/passive", StringComparison.Ordinal), line);
    Assert(!line.Contains("ACCEPT_UNSIGNED", StringComparison.Ordinal), line);
    Assert(line.Contains("/norestart", StringComparison.Ordinal), line);
    Assert(line.Contains("/l*v \"C:\\Logs\\install.log\"", StringComparison.Ordinal), line);
    return Done();
}));

checks.Add(("msiexec: success codes include reboot-required", () =>
{
    Assert(Msiexec.IsSuccess(0), "0 is success");
    Assert(Msiexec.IsSuccess(3010), "3010 means success with pending reboot");
    Assert(!Msiexec.IsSuccess(1602), "1602 is user cancel");
    Assert(!Msiexec.IsSuccess(1603), "1603 is a fatal error");
    return Done();
}));

checks.Add(("installer: a cancelled prompt is reported as cancelled", () =>
{
    var launcher = new FakeLauncher(new ProcessOutcome(false, Msiexec.UserCancelled, "cancelled by user"));
    var store = new UpdaterStore(NewRoot());
    var outcome = new UpdateInstaller(store, launcher).Apply(@"C:\x\a.msi", Path.Combine(NewRoot(), "install.log"));
    Assert(!outcome.Succeeded, "a cancelled install must not report success");
    Assert(outcome.Error?.Contains("permission prompt", StringComparison.OrdinalIgnoreCase) == true,
        outcome.Error ?? "no error text");
    return Done();
}));

// ---------------------------------------------------------------- store
checks.Add(("store: settings round-trip and the download lock excludes a second holder", () =>
{
    var local = NewRoot();
    var store = new UpdaterStore(local);
    var until = new DateTimeOffset(2026, 12, 5, 4, 0, 0, TimeSpan.Zero);
    store.SaveSettings(new UpdaterSettings { AutoCheck = false, NextAllowedUtc = until });
    var loaded = store.LoadSettings();
    Assert(!loaded.AutoCheck, "AutoCheck not persisted");
    Assert(loaded.NextAllowedUtc == until, "nextAllowedUtc not persisted");

    using var first = store.TryLock();
    Assert(first is not null, "first lock must succeed");
    using var second = store.TryLock();
    Assert(second is null, "second lock must be refused");
    return Done();
}));

// ---------------------------------------------------------------- R26/R27: nothing but a newer release
checks.Add(("download: an equal version is refused and nothing is written", () => WithServer(async (server, store, clock) =>
{
    using var http = Client(server);
    var downloader = new PackageDownloader(http, store);
    var result = await downloader.DownloadAsync(
        Release(server, "v0.2.0", "LibreSpatial-0.2.0-x64.msi", new string('a', 64), 4), SemVer.Parse("0.2.0"));
    Assert(!result.Ok, "an equal version must be refused");
    Assert(result.Message.Contains("not newer", StringComparison.OrdinalIgnoreCase), result.Message);
    AssertEq("0", server.Requests.ToString());
    var directory = store.UpdatesDirectory(SemVer.Parse("0.2.0"));
    Assert(!Directory.Exists(directory) || Directory.GetFiles(directory).Length == 0, "a refused download wrote a file");
})));

checks.Add(("download: an older version is refused unless downgrades are allowed", () => WithServer(async (server, store, clock) =>
{
    using var http = Client(server);
    var downloader = new PackageDownloader(http, store);
    var name = "LibreSpatial-0.2.0-x64.msi";
    var bytes = Encoding.UTF8.GetBytes("pretend-msi");
    var hex = Sha.OfBytes(bytes);

    var refused = await downloader.DownloadAsync(Release(server, "v0.2.0", name, hex, bytes.Length), SemVer.Parse("1.0.0"));
    Assert(!refused.Ok, "an older version must be refused while running 1.0.0");
    AssertEq("0", server.Requests.ToString());

    server.Respond(200, Sha.FormatSums([(name, hex)]));
    server.Respond(200, Encoding.UTF8.GetString(bytes));
    var allowed = await downloader.DownloadAsync(
        Release(server, "v0.2.0", name, hex, bytes.Length), SemVer.Parse("1.0.0"), allowDowngrade: true);
    Assert(allowed.Ok, allowed.Message);
    Assert(allowed.MsiPath is not null && File.Exists(allowed.MsiPath), "the downgrade was not written");
})));

checks.Add(("download: a held lock refuses a second download", () => WithServer(async (server, store, clock) =>
{
    using var http = Client(server);
    using var held = store.TryLock();
    Assert(held is not null, "the first lock must succeed");
    var downloader = new PackageDownloader(http, store);
    var result = await downloader.DownloadAsync(
        Release(server, "v0.2.0", "LibreSpatial-0.2.0-x64.msi", new string('a', 64), 4), SemVer.Parse("0.1.0"));
    Assert(!result.Ok, "a locked store must refuse the download");
    Assert(result.Message.Contains("already running", StringComparison.OrdinalIgnoreCase), result.Message);
    AssertEq("0", server.Requests.ToString());
})));

// ---------------------------------------------------------------- cli: the same policy, visible
checks.Add(("cli: download on an equal release says up to date and fetches no package", async () =>
{
    await using var server = new FakeServer();
    server.RespondJson(ReleaseJson(server, "v0.1.0", new string('a', 64), 10));
    var root = NewRoot();
    var (code, output, _) = await RunCli(["download", "--repo", "o/r", "--root", root], server);
    AssertEq("0", code.ToString());
    Assert(output.Contains("already up to date", StringComparison.OrdinalIgnoreCase), output);
    AssertEq("1", server.Requests.ToString());
    var directory = Path.Combine(root, "updates", "0.1.0");
    Assert(!Directory.Exists(directory) || Directory.GetFiles(directory, "*.msi").Length == 0, "a package was fetched");
}));

checks.Add(("cli: apply refuses a non-newer release without --allow-downgrade", async () =>
{
    await using var server = new FakeServer();
    server.RespondJson(ReleaseJson(server, "v0.1.0", new string('a', 64), 10));
    var launcher = new FakeLauncher(new ProcessOutcome(true, 0, null));
    var (code, output, _) = await RunCli(["apply", "--repo", "o/r", "--root", NewRoot()], server, launcher);
    AssertEq("0", code.ToString());
    Assert(output.Contains("already up to date", StringComparison.OrdinalIgnoreCase), output);
    Assert(launcher.LastArguments is null, "msiexec must not run for a non-newer release");
}));

checks.Add(("cli: apply --allow-downgrade hands the package to the installer", async () =>
{
    await using var server = new FakeServer();
    var name = "LibreSpatial-0.1.0-x64.msi";
    var bytes = Encoding.UTF8.GetBytes("pretend-msi");
    var hex = Sha.OfBytes(bytes);
    server.RespondJson(ReleaseJson(server, "v0.1.0", hex, bytes.Length));
    server.Respond(200, Sha.FormatSums([(name, hex)]));
    server.Respond(200, Encoding.UTF8.GetString(bytes));

    var launcher = new FakeLauncher(new ProcessOutcome(true, 0, null));
    var (code, output, _) = await RunCli(["apply", "--repo", "o/r", "--allow-downgrade", "--root", NewRoot()], server, launcher);
    AssertEq("0", code.ToString());
    var msiexecArguments = launcher.LastArguments ?? "";
    Assert(msiexecArguments.Length > 0, "msiexec never started: " + output);
    Assert(msiexecArguments.Contains("/i \"", StringComparison.Ordinal), msiexecArguments);
    Assert(msiexecArguments.Contains("/passive", StringComparison.Ordinal), msiexecArguments);
    Assert(launcher.LastElevate == true, "the install must run elevated");
}));

checks.Add(("cli: --repo reaches the request and is never written to settings", async () =>
{
    await using var server = new FakeServer();
    server.RespondJson(ReleaseJson(server, "v0.2.0", new string('a', 64), 10));
    var root = NewRoot();
    var (code, output, _) = await RunCli(["check", "--repo", "other/repo", "--root", root], server);
    AssertEq("0", code.ToString());
    Assert(server.LastRequest.Contains("/repos/other/repo/", StringComparison.Ordinal), server.LastRequest);
    var settingsPath = Path.Combine(root, "settings.json");
    var text = File.Exists(settingsPath) ? File.ReadAllText(settingsPath) : "";
    Assert(text.Contains("lastCheckUtc", StringComparison.Ordinal), "the check did not persist anything: " + output);
    Assert(!text.Contains("other/repo", StringComparison.Ordinal), "the repository was persisted: " + text);
    Assert(!text.Contains("repository", StringComparison.OrdinalIgnoreCase), text);
}));

// ---------------------------------------------------------------- R28/R29: backoff and the cache
checks.Add(("feed: a 403 persists nextAllowedUtc and the next check makes no request", () => WithServer(async (server, store, clock) =>
{
    var reset = clock.UtcNow.AddMinutes(10).ToUnixTimeSeconds().ToString();
    server.Respond(403, "{\"message\":\"rate limit\"}", ("X-RateLimit-Reset", reset));
    using var http = Client(server);
    var first = await new ReleaseFeed(http, clock, store).GetLatestAsync(SemVer.Parse("0.1.0"));
    AssertEq("RateLimited", first.Status.ToString());
    var until = store.LoadSettings().NextAllowedUtc;
    Assert(until is not null, "nextAllowedUtc was not persisted");
    Assert(until > clock.UtcNow, "nextAllowedUtc must lie in the future");

    var second = await new ReleaseFeed(http, clock, store).GetLatestAsync(SemVer.Parse("0.1.0"));
    AssertEq("RateLimited", second.Status.ToString());
    AssertEq("1", server.Requests.ToString());
    Assert(second.Message.Contains("no request before", StringComparison.OrdinalIgnoreCase), second.Message);
})));

checks.Add(("feed: nextAllowedUtc survives a new store and blocks a forced check", () => WithServer(async (server, store, clock) =>
{
    server.Respond(429, "", ("Retry-After", "120"));
    using var http = Client(server);
    var first = await new ReleaseFeed(http, clock, store).GetLatestAsync(SemVer.Parse("0.1.0"));
    AssertEq("RateLimited", first.Status.ToString());

    var reopened = new UpdaterStore(store.Root, "o/r");
    var second = await new ReleaseFeed(http, clock, reopened).GetLatestAsync(SemVer.Parse("0.1.0"), force: true);
    AssertEq("RateLimited", second.Status.ToString());
    AssertEq("1", server.Requests.ToString());
    Assert(second.RetryAfter is { TotalMinutes: > 1 and < 3 }, $"retry hint was {second.RetryAfter}");
})));

checks.Add(("feed: a second 403 doubles the wait and a success clears it", () => WithServer(async (server, store, clock) =>
{
    using var http = Client(server);
    var feed = new ReleaseFeed(http, clock, store);

    server.Respond(429, "", ("Retry-After", "300"));
    var first = await feed.GetLatestAsync(SemVer.Parse("0.1.0"));
    Assert(first.RetryAfter is { TotalMinutes: > 4.9 and < 5.1 }, $"first wait was {first.RetryAfter}");

    clock.UtcNow = clock.UtcNow.AddMinutes(6);
    server.Respond(429, "", ("Retry-After", "300"));
    var second = await feed.GetLatestAsync(SemVer.Parse("0.1.0"), force: true);
    Assert(second.RetryAfter is { TotalMinutes: > 9.9 and < 10.1 }, $"second wait was {second.RetryAfter}");

    clock.UtcNow = clock.UtcNow.AddMinutes(11);
    server.RespondJson(ReleaseJson(server, "v0.2.0", new string('a', 64), 10));
    var third = await feed.GetLatestAsync(SemVer.Parse("0.1.0"), force: true);
    AssertEq("Available", third.Status.ToString());
    Assert(store.LoadSettings().NextAllowedUtc is null, "a success must clear nextAllowedUtc");
    AssertEq("0", store.ConsecutiveFailures.ToString());
})));

checks.Add(("feed: a 304 refreshes the cache time", () => WithServer(async (server, store, clock) =>
{
    using var http = Client(server);
    var feed = new ReleaseFeed(http, clock, store);
    server.RespondJson(ReleaseJson(server, "v0.2.0", new string('a', 64), 10), "\"etag-1\"").Respond(304, "");

    await feed.GetLatestAsync(SemVer.Parse("0.1.0"));
    clock.UtcNow = clock.UtcNow.AddHours(25);
    var revalidated = await feed.GetLatestAsync(SemVer.Parse("0.1.0"), force: true);
    AssertEq("NotModified", revalidated.Status.ToString());
    AssertEq("0.2.0", revalidated.Release!.Version.ToString());

    var cached = await feed.GetLatestAsync(SemVer.Parse("0.1.0"));
    AssertEq("NotModified", cached.Status.ToString());
    AssertEq("2", server.Requests.ToString());
})));

checks.Add(("feed: the stable and prerelease feeds keep separate cache entries", () => WithServer(async (server, store, clock) =>
{
    using var http = Client(server);
    var feed = new ReleaseFeed(http, clock, store);
    server.RespondJson(ReleaseJson(server, "v0.2.0", new string('a', 64), 10), "\"stable\"");
    server.RespondJson(
        "[" + ReleaseJson(server, "v0.3.0-beta.1", new string('b', 64), 20, prerelease: true) + "]", "\"beta\"");

    var stable = await feed.GetLatestAsync(SemVer.Parse("0.1.0"));
    AssertEq("0.2.0", stable.Release!.Version.ToString());
    var beta = await feed.GetLatestAsync(SemVer.Parse("0.1.0"), new UpdaterSettings { AllowPrerelease = true });
    AssertEq("0.3.0-beta.1", beta.Release!.Version.ToString());
    var cached = await feed.GetLatestAsync(SemVer.Parse("0.1.0"));
    AssertEq("2", server.Requests.ToString());
    AssertEq("0.2.0", cached.Release!.Version.ToString());
})));

checks.Add(("feed: If-None-Match is sent on the prerelease feed too", () => WithServer(async (server, store, clock) =>
{
    using var http = Client(server);
    var feed = new ReleaseFeed(http, clock, store);
    var list = "[" + ReleaseJson(server, "v0.3.0-beta.1", new string('b', 64), 20, prerelease: true) + "]";
    server.RespondJson(list, "\"beta-1\"").Respond(304, "");

    await feed.GetLatestAsync(SemVer.Parse("0.1.0"), new UpdaterSettings { AllowPrerelease = true });
    var second = await feed.GetLatestAsync(
        SemVer.Parse("0.1.0"), new UpdaterSettings { AllowPrerelease = true }, force: true);
    Assert(server.LastRequest.Contains("If-None-Match", StringComparison.OrdinalIgnoreCase), "no If-None-Match on the prerelease feed");
    AssertEq("NotModified", second.Status.ToString());
    AssertEq("0.3.0-beta.1", second.Release!.Version.ToString());
})));

checks.Add(("feed: a cached newer release is reported as available", () => WithServer(async (server, store, clock) =>
{
    using var http = Client(server);
    var feed = new ReleaseFeed(http, clock, store);
    server.RespondJson(ReleaseJson(server, "v0.2.0", new string('a', 64), 10), "\"etag-1\"");

    await feed.GetLatestAsync(SemVer.Parse("0.1.0"));
    var cached = await feed.GetLatestAsync(SemVer.Parse("0.1.0"));
    AssertEq("NotModified", cached.Status.ToString());
    Assert(cached.Release is not null, "a cached answer lost the release");
    Assert(cached.Message.Contains("available", StringComparison.OrdinalIgnoreCase), cached.Message);
    AssertEq("0.2.0", cached.Release!.Version.ToString());
})));

// ---------------------------------------------------------------- D4: the repository is a build-time value
checks.Add(("repository: a build without a stamp has no feed and says so", async () =>
{
    // A release build is stamped, so this check must not depend on the stamp being absent.
    var stamped = UpdateRepository.FromAssembly();
    Assert(stamped is null || UpdateRepository.Normalize(stamped) == stamped, "a stamp must already be OWNER/REPO");
    Assert(UpdateRepository.Normalize("o/r") == "o/r", "a plain owner/repo must survive");
    Assert(UpdateRepository.Normalize("  /o/r/  ") == "o/r", "slashes and spaces must be trimmed");
    Assert(UpdateRepository.Normalize("o") is null, "one segment is not a repository");
    Assert(UpdateRepository.Normalize("o/r/s") is null, "three segments are not a repository");
    Assert(UpdateRepository.Normalize("") is null, "an empty value is not a repository");
    Assert(UpdateRepository.Normalize(null) is null, "null is not a repository");

    await WithServer(async (server, store, clock) =>
    {
        using var http = Client(server);
        var result = await new ReleaseFeed(http, clock, store, () => null).GetLatestAsync(SemVer.Parse("0.1.0"));
        AssertEq("Failed", result.Status.ToString());
        Assert(result.Message.Contains("no update repository", StringComparison.OrdinalIgnoreCase), result.Message);
        AssertEq("0", server.Requests.ToString());
    }, repository: null);
}));

checks.Add(("repository: a malformed override fails before any request", () => WithServer(async (server, store, clock) =>
{
    using var http = Client(server);
    var result = await new ReleaseFeed(http, clock, store).GetLatestAsync(SemVer.Parse("0.1.0"));
    AssertEq("Failed", result.Status.ToString());
    Assert(result.Message.Contains("OWNER/REPO", StringComparison.Ordinal), result.Message);
    AssertEq("0", server.Requests.ToString());
}, repository: "not-a-repo")));

// ---------------------------------------------------------------- R30: settings.json
checks.Add(("settings: camelCase keys, no repository, UTF-8 without BOM, no temp file", () =>
{
    var local = NewRoot();
    var store = new UpdaterStore(local, "a/b");
    var until = new DateTimeOffset(2026, 12, 5, 4, 0, 0, TimeSpan.Zero);
    store.SaveSettings(new UpdaterSettings { AutoCheck = false, AllowPrerelease = true, NextAllowedUtc = until });

    var text = File.ReadAllText(store.SettingsPath);
    Assert(text.Contains("\"autoCheck\"", StringComparison.Ordinal), text);
    Assert(text.Contains("\"allowPrerelease\"", StringComparison.Ordinal), text);
    Assert(text.Contains("\"nextAllowedUtc\"", StringComparison.Ordinal), text);
    Assert(!text.Contains("repository", StringComparison.OrdinalIgnoreCase), "the repository must not be in settings: " + text);

    var bytes = File.ReadAllBytes(store.SettingsPath);
    Assert(!(bytes.Length >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF), "settings.json carries a BOM");
    Assert(!File.Exists(store.SettingsPath + ".tmp"), "a temp file was left behind");
    Assert(store.LoadSettings().NextAllowedUtc == until, "nextAllowedUtc did not round-trip");
    return Done();
}));

checks.Add(("settings: a PascalCase file from an older build is still read", () =>
{
    var store = new UpdaterStore(NewRoot());
    Directory.CreateDirectory(store.Root);
    File.WriteAllText(store.SettingsPath,
        "{\"AutoCheck\":false,\"AllowPrerelease\":true,\"Etag\":\"x\",\"LastCheckUtc\":\"2026-12-04T00:00:00+00:00\"}");
    var loaded = store.LoadSettings();
    Assert(!loaded.AutoCheck, "AutoCheck was not read");
    Assert(loaded.AllowPrerelease, "AllowPrerelease was not read");
    AssertEq("x", loaded.Etag);
    Assert(loaded.LastCheckUtc is not null, "LastCheckUtc was not read");
    return Done();
}));

checks.Add(("cache: entries are keyed by URL and an old single-slot file is ignored", () =>
{
    var store = new UpdaterStore(NewRoot());
    Directory.CreateDirectory(store.Root);
    File.WriteAllText(store.CachePath,
        "{\"Etag\":\"old\",\"FetchedAtUtc\":\"2026-12-04T00:00:00+00:00\",\"Payload\":\"{}\"}");
    Assert(store.LoadCache("https://x/a") is null, "an old single-slot cache answered for a URL");

    var now = new DateTimeOffset(2026, 12, 4, 1, 0, 0, TimeSpan.Zero);
    store.SaveCache("https://x/a", new FeedCache("\"a\"", now, "{\"a\":1}"));
    store.SaveCache("https://x/b", new FeedCache("\"b\"", now, "{\"b\":2}"));
    AssertEq("\"a\"", store.LoadCache("https://x/a")!.Etag);
    AssertEq("\"b\"", store.LoadCache("https://x/b")!.Etag);
    AssertEq("0", store.ConsecutiveFailures.ToString());

    store.SetConsecutiveFailures(3);
    AssertEq("3", new UpdaterStore(store.Root).ConsecutiveFailures.ToString());
    return Done();
}));

// ---------------------------------------------------------------- hand-off: result.json, exit codes, log
checks.Add(("installer: ACCEPT_UNSIGNED is passed only for a recorded consent", () =>
{
    var withConsent = Msiexec.CommandLine(@"C:\x\a.msi", @"C:\l\a.log", acceptUnsigned: true);
    Assert(withConsent.Contains("ACCEPT_UNSIGNED=1", StringComparison.Ordinal), withConsent);
    var withoutConsent = Msiexec.CommandLine(@"C:\x\a.msi", @"C:\l\a.log", acceptUnsigned: false);
    Assert(!withoutConsent.Contains("ACCEPT_UNSIGNED", StringComparison.Ordinal), withoutConsent);

    Assert(!ConsentRecord.HasValue(null), "null is not a recorded consent");
    Assert(!ConsentRecord.HasValue("   "), "blank is not a recorded consent");
    Assert(ConsentRecord.HasValue("2026-12-04T00:00:00Z"), "a value is a recorded consent");
    return Done();
}));

checks.Add(("installer: the install log and the result live under updates\\<version>\\", () =>
{
    var store = new UpdaterStore(NewRoot());
    var installer = new UpdateInstaller(store, new FakeLauncher(new ProcessOutcome(true, 0, null)));
    var version = SemVer.Parse("1.2.3");
    var directory = store.UpdatesDirectory(version);
    AssertEq(Path.Combine(directory, "install.log"), installer.LogPathFor(version));
    AssertEq(Path.Combine(directory, "result.json"), installer.ResultPathFor(version));
    Assert(installer.LogPathFor(version).Contains(Path.Combine("updates", "1.2.3"), StringComparison.Ordinal),
        installer.LogPathFor(version));
    return Done();
}));

// ---------------------------------------------------------------- U5: the hand-off verifies what it runs
checks.Add(("installer: a package outside updates\\<version> is refused before msiexec", () =>
{
    var store = new UpdaterStore(NewRoot());
    var version = SemVer.Parse("1.2.3");
    var elsewhere = Path.Combine(store.Root, "updates", "9.9.9");
    Directory.CreateDirectory(elsewhere);
    var msi = Path.Combine(elsewhere, "LibreSpatial-9.9.9-x64.msi");
    File.WriteAllText(msi, "pretend-msi");
    File.WriteAllText(msi + ".sha256", Sha.OfFile(msi) + "\n");

    var launcher = new FakeLauncher(new ProcessOutcome(true, 0, null));
    var result = new UpdateInstaller(store, launcher).Handoff(version, msi, consentRecorded: false);
    AssertEq("1603", result.ExitCode.ToString());
    AssertEq("0", launcher.Starts.ToString());
    Assert(result.Message?.Contains("updates", StringComparison.OrdinalIgnoreCase) == true, result.Message ?? "no message");
    return Done();
}));

checks.Add(("installer: a package without a digest never reaches msiexec", () =>
{
    var store = new UpdaterStore(NewRoot());
    var version = SemVer.Parse("1.2.3");
    var directory = store.UpdatesDirectory(version);
    Directory.CreateDirectory(directory);
    var msi = Path.Combine(directory, "LibreSpatial-1.2.3-x64.msi");
    File.WriteAllText(msi, "pretend-msi");

    var launcher = new FakeLauncher(new ProcessOutcome(true, 0, null));
    var result = new UpdateInstaller(store, launcher).Handoff(version, msi, consentRecorded: false);
    AssertEq("1603", result.ExitCode.ToString());
    AssertEq("0", launcher.Starts.ToString());
    Assert(result.Message?.Contains("SHA-256", StringComparison.OrdinalIgnoreCase) == true, result.Message ?? "no message");
    return Done();
}));

checks.Add(("installer: a tampered package is refused and msiexec never starts", () =>
{
    var store = new UpdaterStore(NewRoot());
    var version = SemVer.Parse("1.2.3");
    var directory = store.UpdatesDirectory(version);
    Directory.CreateDirectory(directory);
    var msi = Path.Combine(directory, "LibreSpatial-1.2.3-x64.msi");
    File.WriteAllText(msi, "pretend-msi");
    File.WriteAllText(msi + ".sha256", new string('0', 64) + "\n");

    var launcher = new FakeLauncher(new ProcessOutcome(true, 0, null));
    var result = new UpdateInstaller(store, launcher).Handoff(version, msi, consentRecorded: false);
    AssertEq("1603", result.ExitCode.ToString());
    AssertEq("0", launcher.Starts.ToString());
    Assert(result.Message?.Contains("SHA-256", StringComparison.OrdinalIgnoreCase) == true, result.Message ?? "no message");
    return Done();
}));

checks.Add(("installer: the package is held unwritable while msiexec runs", () =>
{
    var store = new UpdaterStore(NewRoot());
    var version = SemVer.Parse("1.2.3");
    var directory = store.UpdatesDirectory(version);
    Directory.CreateDirectory(directory);
    var msi = Path.Combine(directory, "LibreSpatial-1.2.3-x64.msi");
    File.WriteAllText(msi, "pretend-msi");
    File.WriteAllText(msi + ".sha256", Sha.OfFile(msi) + "\n");

    var refusedWhileRunning = false;
    var launcher = new FakeLauncher(new ProcessOutcome(true, 0, null), path =>
    {
        try
        {
            using var writer = new FileStream(path, FileMode.Open, FileAccess.Write, FileShare.None);
        }
        catch (IOException)
        {
            refusedWhileRunning = true;
        }
    });
    var result = new UpdateInstaller(store, launcher).Handoff(version, msi, consentRecorded: false);
    AssertEq("0", result.ExitCode.ToString());
    Assert(refusedWhileRunning, "msiexec could open the package for writing while it ran");

    using var after = new FileStream(msi, FileMode.Open, FileAccess.Write, FileShare.None);
    Assert(after.CanWrite, "the hold must be released once msiexec exits");
    return Done();
}));

checks.Add(("installer: a refused elevation writes result.json and no install log", () =>
{
    var store = new UpdaterStore(NewRoot());
    var launcher = new FakeLauncher(new ProcessOutcome(false, Msiexec.ElevationRefused, "the elevation prompt was refused"));
    var installer = new UpdateInstaller(store, launcher);
    var version = SemVer.Parse("1.2.3");
    var msi = WritePackage(store.UpdatesDirectory(version));

    var result = installer.Handoff(version, msi, consentRecorded: false);
    AssertEq("1223", result.ExitCode.ToString());
    Assert(launcher.LastArguments is not null, "msiexec never started");
    Assert(launcher.LastArguments!.Contains("/passive", StringComparison.Ordinal), launcher.LastArguments);
    Assert(launcher.LastElevate == true, "the install must run elevated");

    var json = File.ReadAllText(installer.ResultPathFor(version));
    Assert(json.Contains("\"version\":\"1.2.3\"", StringComparison.Ordinal), json);
    Assert(json.Contains("\"exitCode\":1223", StringComparison.Ordinal), json);
    Assert(json.Contains("\"log\"", StringComparison.Ordinal), json);
    Assert(!File.Exists(installer.LogPathFor(version)), "a refused prompt must not write an install log");
    return Done();
}));

checks.Add(("installer: 1602 and 3010 keep their contract meaning", () =>
{
    var store = new UpdaterStore(NewRoot());
    var version = SemVer.Parse("1.2.3");
    var msi = WritePackage(store.UpdatesDirectory(version), "a.msi");

    var declined = new UpdateInstaller(store, new FakeLauncher(new ProcessOutcome(false, Msiexec.UserCancelled, "declined")))
        .Handoff(version, msi, consentRecorded: true);
    AssertEq("1602", declined.ExitCode.ToString());
    Assert(!declined.RestartRequired, "a declined install does not ask for a restart");

    var reboot = new UpdateInstaller(store, new FakeLauncher(new ProcessOutcome(true, Msiexec.SuccessRebootRequired, null)))
        .Handoff(version, msi, consentRecorded: true);
    AssertEq("3010", reboot.ExitCode.ToString());
    Assert(reboot.RestartRequired, "3010 means a restart is required");
    Assert(!new ProcessOutcome(false, Msiexec.ElevationRefused, "x").RestartRequired, "1223 is not a restart");
    return Done();
}));

checks.Add(("cli: stamp prints the version and repository this build carries", async () =>
{
    var (code, output, _) = await RunCli(["stamp"], null);
    AssertEq("0", code.ToString());
    Assert(output.Contains("version=", StringComparison.Ordinal), output);
    Assert(output.Contains("repository=", StringComparison.Ordinal), output);
    await Done();
}));

checks.Add(("cli: apply --handoff makes no request and records the result", async () =>
{
    await using var server = new FakeServer();
    var root = NewRoot();
    var directory = Path.Combine(root, "updates", "1.2.3");
    var msi = WritePackage(directory);

    var launcher = new FakeLauncher(new ProcessOutcome(true, 0, null));
    var (code, _, errors) = await RunCli(["apply", "--handoff", msi, "--root", root], server, launcher);
    AssertEq("0", code.ToString());
    AssertEq("0", server.Requests.ToString());
    Assert(File.Exists(Path.Combine(directory, "result.json")), "result.json missing: " + errors);
    Assert(launcher.LastArguments!.Contains("/passive", StringComparison.Ordinal), launcher.LastArguments);
    Assert(launcher.LastArguments.Contains("/norestart", StringComparison.Ordinal), launcher.LastArguments);

    var junk = Path.Combine(root, "updates", "latest");
    Directory.CreateDirectory(junk);
    var junkMsi = Path.Combine(junk, "a.msi");
    File.WriteAllText(junkMsi, "x");
    var (badCode, _, badErrors) = await RunCli(["apply", "--handoff", junkMsi, "--root", root], server, launcher);
    AssertEq("1", badCode.ToString());
    Assert(!File.Exists(Path.Combine(junk, "result.json")), "a refused hand-off wrote result.json");
    Assert(badErrors.Length > 0, "the refusal must explain itself");
}));

checks.Add(("download: a human-only .msi.sha256 is never read", async () =>
{
    var store = new UpdaterStore(NewRoot());
    var version = SemVer.Parse("0.2.0");
    var assets = new ReleaseAsset[]
    {
        new("LibreSpatial-0.2.0-x64.msi", "http://127.0.0.1:1/LibreSpatial-0.2.0-x64.msi", 3, null),
        new("LibreSpatial-0.2.0-x64.msi.sha256", "http://127.0.0.1:1/LibreSpatial-0.2.0-x64.msi.sha256", 65, null),
    };
    var release = new ReleaseInfo("v0.2.0", version, "0.2.0", "", DateTimeOffset.UnixEpoch, false, assets);
    using var http = new HttpClient();
    var result = await new PackageDownloader(http, store).DownloadAsync(release, SemVer.Parse("0.1.0"));
    Assert(!result.Ok, "a release without a machine-readable digest must not download");
    Assert(result.Message.Contains("SHA-256", StringComparison.Ordinal), result.Message);
    var directory = store.UpdatesDirectory(version);
    Assert(!Directory.Exists(directory) || Directory.GetFiles(directory).Length == 0, "nothing may be written");
}));

checks.Add(("cli: a hand-off without --restart keeps the contract code", async () =>
{
    await using var server = new FakeServer();
    var root = NewRoot();
    var directory = Path.Combine(root, "updates", "1.2.3");
    var msi = WritePackage(directory);

    var launcher = new FakeLauncher(new ProcessOutcome(true, Msiexec.SuccessRebootRequired, null));
    var (code, output, _) = await RunCli(["apply", "--handoff", msi, "--root", root], server, launcher);
    AssertEq("3010", code.ToString());
    AssertEq("1", launcher.Starts.ToString());
    Assert(output.Contains("restart the machine", StringComparison.Ordinal), output);
    var json = File.ReadAllText(Path.Combine(directory, "result.json"));
    Assert(json.Contains("\"exitCode\":3010", StringComparison.Ordinal), json);
    Assert(!json.Contains("restart\"", StringComparison.Ordinal), "result.json keeps its three fields: " + json);

    // A restart target that cannot start is reported, and never rewrites the contract code.
    var missing = Path.Combine(root, "no-tray.exe");
    var (againCode, _, errors) = await RunCli(["apply", "--handoff", msi, "--restart", missing, "--root", root], server, launcher);
    AssertEq("3010", againCode.ToString());
    Assert(errors.Contains("could not start", StringComparison.Ordinal), errors);
}));

// ---------------------------------------------------------------- run
var failures = 0;
var started = DateTimeOffset.UtcNow;
foreach (var (name, run) in checks)
{
    try
    {
        await run();
        Console.WriteLine($"PASS  {name}");
    }
    catch (Exception ex)
    {
        failures++;
        Console.WriteLine($"FAIL  {name}");
        Console.WriteLine($"      {ex.Message}");
    }
}

var elapsed = DateTimeOffset.UtcNow - started;
Console.WriteLine($"\n{checks.Count - failures}/{checks.Count} checks passed in {elapsed.TotalMilliseconds:0} ms");
TryDelete(root);
return failures == 0 ? 0 : 1;

// ---------------------------------------------------------------- helpers
static Task Done() => Task.CompletedTask;

static void Assert(bool condition, string message)
{
    if (!condition)
        throw new AssertFailed(message);
}

static void AssertEq(string expected, string actual)
{
    if (!string.Equals(expected, actual, StringComparison.Ordinal))
        throw new AssertFailed($"expected '{expected}', got '{actual}'");
}

static HttpClient Client(FakeServer? server = null) =>
    server is null
        ? new HttpClient { Timeout = TimeSpan.FromSeconds(10) }
        : new HttpClient(new RewritingHandler(server)) { Timeout = TimeSpan.FromSeconds(10) };

static string NewRoot() => Path.Combine(Path.GetTempPath(), "os-selftest-" + Guid.NewGuid().ToString("N")[..10]);

// A package with the digest the hand-off now requires beside it (review U5).
static string WritePackage(string directory, string name = "LibreSpatial-1.2.3-x64.msi")
{
    Directory.CreateDirectory(directory);
    var path = Path.Combine(directory, name);
    File.WriteAllText(path, "x");
    PackageIntegrity.WriteDigest(path, Sha.OfFile(path));
    return path;
}

static async Task WithServer(Func<FakeServer, UpdaterStore, FixedClock, Task> body, string? repository = "o/r")
{
    await using var server = new FakeServer();
    var store = new UpdaterStore(NewRoot(), repository);
    await body(server, store, new FixedClock());
}

static async Task<(int Code, string Out, string Err)> RunCli(
    string[] args, FakeServer? server, IProcessLauncher? launcher = null)
{
    using var http = Client(server);
    var output = new StringWriter();
    var errors = new StringWriter();
    var environment = new CliEnvironment(
        http,
        launcher ?? new FakeLauncher(new ProcessOutcome(false, Msiexec.Failure, "no launcher in this check")),
        new FixedClock(),
        output,
        errors);
    var code = await Cli.RunAsync(args, environment);
    return (code, output.ToString(), errors.ToString());
}

static ReleaseInfo Release(FakeServer server, string tag, string name, string? digest, long size) =>
    new(tag, SemVer.Parse(tag), "LibreSpatial " + tag, "notes", null, false,
    [
        new ReleaseAsset(name, $"{server.BaseUrl}/{name}", size, digest is null ? null : "sha256:" + digest),
        new ReleaseAsset(Sha.SumsAssetName, $"{server.BaseUrl}/{Sha.SumsAssetName}", 100, null),
    ]);

static string ReleaseJson(FakeServer server, string tag, string? digest, long size, bool prerelease = false)
{
    var name = $"LibreSpatial-{tag.TrimStart('v')}-x64.msi";
    var payload = new
    {
        tag_name = tag,
        name = "LibreSpatial " + tag,
        body = "release notes",
        published_at = "2026-12-01T10:00:00Z",
        prerelease,
        draft = false,
        assets = new object[]
        {
            new
            {
                name,
                browser_download_url = $"{server.BaseUrl}/{name}",
                size,
                digest = digest is null ? null : "sha256:" + digest,
            },
            new
            {
                name = Sha.SumsAssetName,
                browser_download_url = $"{server.BaseUrl}/{Sha.SumsAssetName}",
                size = 100,
                digest = (string?)null,
            },
        },
    };
    return JsonSerializer.Serialize(payload);
}

static void TryDelete(string path)
{
    try
    {
        if (Directory.Exists(path))
            Directory.Delete(path, recursive: true);
    }
    catch (IOException)
    {
        // a temp folder left behind is not a test failure
    }
}

internal sealed class FixedClock : IClock
{
    public DateTimeOffset UtcNow { get; set; } = new(2026, 12, 4, 0, 30, 0, TimeSpan.Zero);
}

internal sealed class FakeLauncher : IProcessLauncher
{
    private readonly ProcessOutcome _outcome;
    private readonly Action<string>? _onStart;
    public FakeLauncher(ProcessOutcome outcome, Action<string>? onStart = null)
    {
        _outcome = outcome;
        _onStart = onStart;
    }
    public string? LastArguments { get; private set; }
    public bool? LastElevate { get; private set; }
    public int Starts { get; private set; }

    public ProcessOutcome Start(string fileName, string arguments, bool elevate)
    {
        LastArguments = arguments;
        LastElevate = elevate;
        Starts++;
        _onStart?.Invoke(PackageIntegrityProbe.PathFromArguments(arguments));
        return _outcome;
    }
}

internal static class PackageIntegrityProbe
{
    public static string PathFromArguments(string arguments)
    {
        var start = arguments.IndexOf('"');
        var end = arguments.IndexOf('"', start + 1);
        return start >= 0 && end > start ? arguments.Substring(start + 1, end - start - 1) : "";
    }
}

internal sealed class AssertFailed : Exception
{
    public AssertFailed(string message) : base(message) { }
}
