// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Minimal line logger for the APO. audiodg gives the APO no console and no event log
// channel, so the only place a link failure can be explained is a file. Nothing here is
// called from APOProcess: logging happens in Initialize, LockForProcess and the bypass
// watcher only, so the RT path never allocates or touches the disk.
#pragma once

#include <string>

namespace librespatial {
namespace detail {

// %ProgramData%\LibreSpatial without a trailing separator, or empty when it cannot be found.
// The environment variable comes first (tests and normal processes), then the Known Folder API,
// because a process the audio service starts is not guaranteed to inherit the variable.
std::wstring ProgramDataRoot();

// Appends one line to %ProgramData%\LibreSpatial\logs\apo.log, rotating at 256 KiB. When that
// file cannot be opened, the line goes to librespatial-apo.log in the process's temp directory,
// prefixed with the Win32 error of the failed open, so a dead log is itself explained. The audio
// path never depends on either write succeeding.
void LogLine(const wchar_t* format, ...);

}  // namespace detail
}  // namespace librespatial
