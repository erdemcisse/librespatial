# Distribution and auto-update contract

This is the contract between three things that must not drift apart: the CI release job,
the GitHub release it publishes, and the updater inside the app. If you change one, change
this file. Owner decisions D1-D8 are recorded in `docs/STATUS.md`; the install, upgrade and
uninstall sequences the MSI runs are in [`INSTALL.md`](INSTALL.md).

## 1. Release artefacts

Every release attaches exactly these files:

| Asset | Contents |
| --- | --- |
| `LibreSpatial-<version>-x64.msi` | the installer, built by CI from the tag, unsigned (see `INSTALL.md`) |
| `LibreSpatial-<version>-x64.msi.sha256` | hex digest of the MSI, for checking by hand |
| `SHA256SUMS.txt` | `<hex>  <filename>` lines for **every other asset, the MSI included**, `sha256sum -c` compatible |
| `sbom.spdx.json` | SPDX inventory of the shipped binaries and their licences |

`<version>` is the tag without its leading `v`: tag `v0.2.0` → `LibreSpatial-0.2.0-x64.msi`.

The updater verifies against `SHA256SUMS.txt` first and falls back to the release API's
per-asset `digest` field when the sums file is absent. It does not read the `.msi.sha256`
file; that file is for people (R31).

Draft releases are invisible to the updater (`/releases/latest` ignores them), which is what
staging is for. Pre-releases are visible only to users who opted into betas.

## 2. Version numbers (R36)

- **One source.** The tag is the only place a version is typed. CI passes it to every build:
  `dotnet` builds get `-p:Version=<version>` (read by a shared `Directory.Build.props`), the
  CMake build gets it as a cache variable, and WiX gets it as a preprocessor variable. The
  hard-coded `0.1.0` in the project files is the local-build default only.
- **App / assembly version**: semver `MAJOR.MINOR.PATCH`, plus `-beta.N` for pre-releases,
  written into `AssemblyInformationalVersion`. All shipped binaries carry the same semver, so
  the tray's own version is the installed product's semver. Apps / Programs and Features shows
  the encoded `ProductVersion` below instead (for example `0.2.99` for `0.2.0`); the tray's
  About text shows the semver.
- **MSI `ProductVersion`**: Windows Installer accepts `MAJOR.MINOR.BUILD`, MAJOR and MINOR
  ≤ 255, BUILD ≤ 65 535, and compares only those three fields. To keep beta → final upgrades
  working, BUILD encodes the pre-release:

  | Tag | ProductVersion |
  | --- | --- |
  | `v0.2.0-beta.1` | `0.2.1` (PATCH × 100 + N) |
  | `v0.2.0-beta.2` | `0.2.2` |
  | `v0.2.0` | `0.2.99` (PATCH × 100 + 99) |
  | `v0.2.1` | `0.2.199` |

  So PATCH ≤ 654 and N ≤ 98. The release job fails a tag outside those limits.
- A version is one-way: never re-tag or re-upload an asset. The updater never installs the
  version that is running or an older one (§4), so a bad release is fixed by publishing a
  higher one.

## 3. The feed

```
GET https://api.github.com/repos/<OWNER>/<REPO>/releases/latest
Accept: application/vnd.github+json
X-GitHub-Api-Version: 2022-11-28
User-Agent: LibreSpatial-Updater/<version>
If-None-Match: <etag from the previous successful check>
```

With betas enabled the updater reads `GET …/releases?per_page=20` instead and picks the
highest non-draft version.

Fields used, and nothing else: `tag_name`, `name`, `body`, `published_at`, `prerelease`,
`draft`, `assets[].name`, `assets[].browser_download_url`, `assets[].size`, `assets[].digest`.

**Where `<OWNER>/<REPO>` comes from (D4).** It is a **build-time value** (an MSBuild property
stamped into the updater assembly), so the same source builds the shipped product (the public
repository, D3) and the update-proof build (a throwaway repository) and the two binaries
differ only in that value. Nothing hard-codes it, and `settings.json` does not carry it.
Self-tests inject a repository through the store's test override, never through user
settings.

**Rate limits (R28, R29).** Unauthenticated GitHub API allows 60 requests per hour per IP.
The updater therefore:

- checks automatically at most once per 24 h, measured from `lastCheckUtc`; a manual "check
  now" may run sooner but still respects `nextAllowedUtc`;
- always sends `If-None-Match`; a `304` counts as a successful check and refreshes the cache
  time (otherwise every call after the first day would hit the network);
- keys the response cache by request URL, so the stable and beta feeds never overwrite each
  other;
- on `403`/`429` stores `nextAllowedUtc` (from `Retry-After` or `X-RateLimit-Reset`, doubling
  on each consecutive failure, capped at 24 h) in `settings.json` and makes no request before
  it, across restarts;
- reports "newer version available" from the cached answer too: a check inside the 24 h
  window that finds the cached release newer than the running version says so, it does not
  hide it behind "not modified".

A failed check is not an error the user must see: it shows "last checked …" and moves on.

**No other network traffic exists.** No telemetry, no identifiers, no analytics endpoint.
The check can be switched off; when it is off the app makes no requests at all.

## 4. Update state machine

```
Idle ──(timer/manual)──> Checking ──> UpToDate ──> Idle
                            │
                            ├──(404, no release yet)──> UpToDate (with note)
                            ├──(network/rate limit)───> CheckFailed ──(nextAllowedUtc)──> Idle
                            └──(strictly newer version)> Available
Available ──(user clicks Update)──> Downloading ──> Verifying ──> ReadyToApply
                                                        │
                                                   (mismatch) ──> Failed (asset discarded)
ReadyToApply ──(user confirms)──> HandedOff ──(tray exits; helper waits on msiexec)
HandedOff ──(helper writes result.json, starts the tray)──> Running(new version)  exit 0
                                                       ├──> RestartRequired        exit 3010
                                                       └──> Failed (log path shown) any other
```

Rules that make this safe:

- **Nothing is applied without a click.** Silent download is allowed; silent install is not,
  because it stops the audio service under a running user.
- **Only strictly newer versions (R26).** Check, download and apply all refuse a release whose
  version is equal to or lower than the running one. `--allow-downgrade` on the CLI is the
  only way past that rule, for recovery by hand.
- **Verify before execute.** Size must match the asset metadata and the SHA-256 must match
  `SHA256SUMS.txt` (or the `digest` field, §1). A mismatch deletes the download and reports
  the expected vs actual digest. This proves integrity against a corrupted download or a
  tampered mirror; it does **not** prove authorship, and the docs say so instead of implying
  otherwise.
- **One update at a time.** The downloader takes a lock file,
  `%LOCALAPPDATA%\LibreSpatial\updates\.lock`, and a second instance that cannot take it
  stops with a message.
- **Hand-off, not wait (R21).** The MSI replaces the tray's own files, so the tray cannot wait
  for it. The tray copies the updater CLI into `%LOCALAPPDATA%\LibreSpatial\updates\<version>\helper\`
  (outside `%ProgramFiles%`, so the MSI never replaces it), starts it as `osupdate apply
  --handoff <msi>`, and exits. The helper runs **as the signed-in user, not elevated**. It
  starts `msiexec /i <msi> /passive /norestart ACCEPT_UNSIGNED=1 /l*v <log>` through the
  shell's elevation request ("runas"), so the UAC prompt belongs to that launch: a refused
  prompt fails the launch itself with 1223, before msiexec runs, and is reported as such.
  `/norestart` keeps `/passive` from restarting the machine by itself; a needed restart comes
  back as 3010. `ACCEPT_UNSIGNED=1` is passed only
  when the consent record `ConsentUnsigned` exists (D5, `INSTALL.md`). The helper waits for
  msiexec, writes `result.json` (`{ "version": "<target>", "exitCode": <n>, "log": "<path>" }`)
  next to the download, and starts the installed tray, which therefore also runs unelevated.
  The tray reads `result.json` on start and reports it.
- **Exit codes.** `0` success; `3010` success, **restart required** (shown as such, never as
  "running the new version"); `1602` the user declined consent; `1223` the user refused the
  UAC prompt; anything else is a failure and the previous version stays installed.
- **Transactional apply (R17).** Windows Installer is the transaction. Its file changes roll
  back by themselves; every registry and service change is made by a custom action that has a
  rollback action, listed in the install, uninstall, upgrade and repair tables of `INSTALL.md`. A failed update leaves the
  previous version installed and its effect in place.

## 5. Paths and settings

| Path | Purpose |
| --- | --- |
| `%LOCALAPPDATA%\LibreSpatial\updates\<version>\` | downloaded MSI, sums, `helper\`, `result.json`, install log; safe to delete once reported |
| `%LOCALAPPDATA%\LibreSpatial\settings.json` | updater settings, schema below |
| `%ProgramData%\LibreSpatial\backup\<device>\<timestamp>\` | `FxProperties` backup (JSON + `.reg`), Administrators and SYSTEM only |
| `%ProgramData%\LibreSpatial\config\config.json` | the bypass switch the effect reads; schema in `PLATFORM.md` §5 |

`settings.json` (R30) is written with camelCase keys, UTF-8 without BOM, atomically (temp file
in the same folder, then replace). Keys:

| Key | Type | Default |
| --- | --- | --- |
| `autoCheck` | bool | `true` |
| `allowPrerelease` | bool | `false` |
| `lastCheckUtc` | ISO 8601 string or `null` | `null` |
| `nextAllowedUtc` | ISO 8601 string or `null` | `null` |
| `etag` | string | `""` |

Updater settings live only here, never in `config.json`.

## 6. CI release job

Triggered by a tag matching `v*`:

1. Build `Release|x64` for `core/`, `tests/`, `apo/` (`-DBUILD_APO=ON`) and the .NET projects,
   all with the version from the tag (§2) and the feed repository (§3). The effect build goes
   into `build-apo`, where `installer/wix/build.ps1` reads it.
2. Run `ctest`, the updater self-test, `tools/licence_gate.py`, `tools/forbidden_terms.py` and
   `tests/release_check.py`. Every self-test runs with `--no-build` against the stamped output,
   and a step asserts that the packaged binaries carry the tag version and the repository stamp.
3. Build the MSI with the WiX version pinned in the repo-local dotnet tool manifest
   (`dotnet tool restore`, D1): the same pinned version on developer machines and in CI.
   `build.ps1` names the file with the encoded ProductVersion (`LibreSpatial-0.2.199-x64.msi`
   for tag `0.2.1`); the stage step copies that built name and publishes it as
   `LibreSpatial-0.2.1-x64.msi`, the name the updater and `SHA256SUMS.txt` use.
4. Generate `SHA256SUMS.txt` and `sbom.spdx.json`.
5. Create the GitHub release with the GitHub CLI that the hosted runner already provides
   (`gh release create`), uploading all four assets, not as a draft, marked pre-release when
   the tag has a `-beta.N` suffix. No third-party release action.
6. Fail the job if any asset is missing — an incomplete release is worse than a failed one,
   because the updater would see a version it cannot install.

The tag itself is the source of truth for the version; nothing is typed by hand a second time.

## 7. First publish checklist

- [ ] public repository `LibreSpatial` created under the owner's account, default branch
      `main` (D3, D8); local `master` renamed to `main` before the first commit
- [ ] the shipped build's feed repository set to that repository (§3)
- [ ] tag `v0.1.0` pushed → release contains all four assets
- [ ] updater CLI `--check` against the live repository prints the tag it just published
- [ ] update proof in the **throwaway repository** (D4): a build pointed at it installs `0.1.0`,
      a second tag `0.1.1` is offered, applied, and reported as the new version after the
      `audiosrv` restart
- [ ] uninstall passes every row of the byte-identical table in `INSTALL.md`

## 8. If the repository moves

Renaming the repository keeps GitHub redirects alive, but the updater must not depend on that:
the feed repository is one build-time value, so ship a patch release built with the new value,
and keep the old release reachable for one cycle.

## 9. Where the code does not match this contract yet

| Contract | Today | Owner |
| --- | --- | --- |
| Only strictly newer versions are downloaded or applied | `osupdate download` / `apply` act when the check returns up to date | WP3 (R26) |
| Lock file; `--allow-downgrade` | `UpdaterStore.TryLock` exists but nothing calls it; no such CLI flag | WP3 (R27) |
| `nextAllowedUtc`, 304 refreshes the cache, cache keyed by URL, newer cached release reported | backoff not persisted, 304 does not refresh, one shared cache slot, cached result returns "not modified" | WP3 (R28, R29) |
| camelCase `settings.json` without `repository` | PascalCase, extra `Repository` field | WP3 (R30) |
| Repository as a build-time value | placeholder constant `ReleaseFeed.DefaultRepository` | WP3 (D4) |
| Hand-off helper with `result.json`, `/norestart`; 1223 for a refused UAC prompt | the installer class waits on msiexec in-process, passes `/qn`, and maps a refused UAC prompt to 1602 | WP3, WP4 |
| `If-None-Match` on every request | not sent on the beta feed (`ReleaseFeed.cs`) | WP3 |
| Install log in `updates\<version>\` | written as `updates\install-<version>.log` (`Installer.cs`) | WP3 |
| No repository in settings | the CLI's `--repo` option writes it into `settings.json` (`Program.cs`) | WP3 |
| `.msi.sha256` is for people only | a comment in `Sha.cs` still calls the per-asset `.sha256` the required check | WP3 |
| Version from the tag, ProductVersion encoding | `0.1.0` hard-coded in the project and CMake files | WP6 |
| Pinned WiX, release job | WiX not installed; no release workflow | WP5, WP6 |
