---
name: live-apo-check
description: Install, verify and restore the effect on this machine and read what the audio engine logged. Use for any step that writes HKLM, disables the audio signature check, restarts audiosrv or plays a test tone. Needs the owner's go-ahead per session.
---

# Live APO check

The only procedure that touches the real audio stack. Everything else in the repository is
portable; this is not. Facts behind each step: `docs/PLATFORM.md` sections 1-4 and 6.

## 0. Preconditions (stop if one fails)

- The owner said yes to a live run **in this session**. A yes from an earlier session or from
  a document does not count.
- You hold the `LIVE` row in `docs/STATUS.md` ("Work packages").
- The green baseline passes (`AGENTS.md` section 3).
- `powershell` 5.1 only (`pwsh` is not installed).

## 1. Running elevated and still seeing the output

An elevated process cannot print into your session. Use a runner script that writes a file,
and start it with `Start-Process powershell -Verb RunAs -Wait -PassThru` (whether a UAC
dialog appears depends on the machine's UAC settings). In the runner:

- write the capture with `[IO.File]::WriteAllLines` only. Mixing `*>` (UTF-16) with
  `Out-File -Encoding utf8` garbles the exit-code line;
- capture `$LASTEXITCODE` of the installer before anything else runs.

Write runner scripts with a file-writing tool, not a shell heredoc: a heredoc in the Bash tool
collapsed `\\` to `\` and produced a false regex result once.

## 2. Baseline, before the first write

```
$ep = '{<endpoint-guid>}'   # the test endpoint's GUID from Probe; endpoints change
reg export "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render\$ep\FxProperties" build\baseline-fx.reg /y
reg query HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Audio > build\baseline-audio.txt
reg query HKLM\SOFTWARE\LibreSpatial          # expect exit 1 (absent)
```

Rename `%ProgramData%\LibreSpatial\logs\apo.log` (if present) so only this run's lines remain.
Record the SHA-256 of `baseline-fx.reg` in the ledger.

## 3. Apply

```
powershell -NoProfile -ExecutionPolicy Bypass -File installer\Install.ps1 -Action Apply -Slot SFX -EndpointGuid $ep -AllowUnsigned -Apply
```

Pass: `backup … (displaced {…})` names the CLSID that was in the slot, and
`verified … slot SFX = {7F3C1A52-…}`.

## 4. Observe - the traps that cost a session

- **The engine loads the effect only while a stream plays to that endpoint.** Idle means
  "not loaded", and that is not a failure.
- **Play to the endpoint explicitly.** Several endpoints may be active and the default device
  may be another one: `build-apo\Release\os_loopback.exe --endpoint {0.0.0.00000000}.$ep`.
  Without `--endpoint` you measure the wrong device (a -2.66 dBFS peak once came from other
  audio on the default device).
- **Check modules elevated and during the stream**: start the loopback with
  `Start-Process -PassThru`, wait about 1.5 s, then `tasklist /m LibreSpatialApo.dll`. A pass
  reads `audiodg.exe <pid> LibreSpatialApo.dll`.
- **Audio level**: the loopback tone is about -54 dBFS on purpose; a pass is within 1 dB of
  `peak_dbfs=-53.98`.
- **Log**: read `%ProgramData%\LibreSpatial\logs\apo.log` and keep only lines whose `[pid]` is
  the audiodg PID. If that file is missing, look for the fallback log the APO writes when the
  primary cannot be opened: `librespatial-apo.log` in the engine process's temp directory
  (expected `C:\Windows\ServiceProfiles\LocalService\AppData\Local\Temp`; also check
  `C:\Windows\Temp`, and `C:\Windows`: with no environment the temp lookup falls back to the
  Windows directory, which the service account cannot write - audit A3). Each fallback line
  carries `primary=<path> err=<Win32 error>`. As of 2026-12-04 the engine wrote **no** line
  anywhere (STATUS rows 33, 34); the fallback has not run live yet (row 38).
- **Confirm the loaded DLL is the current build**: the module's path and `Get-FileHash` must
  equal `build-apo\Release\LibreSpatialApo.dll`.
- **No log at all** means "Initialize never logged", not "logging is broken". The leading
  causes are a refused format (audit A30: the endpoint runs `WAVE_FORMAT_EXTENSIBLE`, tag 65534)
  and a missing system-effects interface (A1). Follow the ordered observations at the end of
  `docs/AUDIT-2026-12-04.md` section 3 before guessing; one unforced guess (the
  write-restricted SID, row 34) already cost a restart cycle.

The four step-1 pass lines (all from the audiodg PID): `Initialize size=… data=yes`,
`child resolve ok clsid={…} via=device`, `child create ok`, `child lock ok … latency=<child>`.
The log prints the child's latency only; `GetLatency` adds 13333 on top.

## 5. Restore and prove it

```
powershell -NoProfile -ExecutionPolicy Bypass -File installer\Install.ps1 -Action Restore -EndpointGuid $ep -Apply
reg export "…\$ep\FxProperties" build\after.reg /y
```

Pass: `Get-FileHash` of `after.reg` equals the baseline's; `reg query …\Audio` text equals
`baseline-audio.txt`; `HKLM\SOFTWARE\LibreSpatial` absent; no APO registration; during a stream
to the endpoint `tasklist /m LibreSpatialApo.dll` finds nothing.

Known defect (2026-12-04, STATUS row 35): `Remove-Item` on the empty
`HKLM\SOFTWARE\LibreSpatial` is refused, the script stops **before** its `audiosrv` restart, and
the running engine keeps the old chain. Until the installer is fixed, finish with
`reg delete HKLM\SOFTWARE\LibreSpatial /f` and `Restart-Service audiosrv -Force` (elevated), then
re-check the pass list.

## 6. Leave the machine as you found it

Release the `LIVE` row only when step 5 passes. `%ProgramData%\LibreSpatial` (config, logs) is
kept by design; note anything else you changed there. One ledger row per command, including
the ones that failed.
