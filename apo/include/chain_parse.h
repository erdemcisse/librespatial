// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Pure text helpers used by the APO chain loader. Nothing here touches the registry,
// COM or the file system, so the table-driven test in tests/chain_unit.cpp can cover
// every branch without an audio device.
#pragma once

#include <windows.h>

#include <string>

namespace librespatial {

// "{7F3C1A52-9B21-4A11-8E5E-2C44911D6AE0}" -> same text, upper case, braces.
// Accepts lower case and a missing brace pair; rejects anything CLSIDFromString rejects.
bool NormalizeClsidText(const wchar_t* text, std::wstring* normalized);

// "{0.0.0.00000000}.{1f2e3d4c-5b6a-4789-8abc-def012345678}" -> "{1F2E3D4C-...}".
// This is the MMDevices key name Install.ps1 stores the backup under.
bool EndpointIdToKey(const wchar_t* device_id, std::wstring* key);

// "SFX|{C9453E73-...}|C:\backup\....json" -> slot name + normalized CLSID.
// The record is written by installer/Install.ps1; a field may be empty but the
// separator count must be exactly two.
bool SplitOriginalApoRecord(const wchar_t* record, std::wstring* slot, std::wstring* clsid,
                            std::wstring* backup);

// The single boolean the tray writes to config.json (docs/PLATFORM.md 5.1). Deliberately not a
// JSON parser: the file has exactly two keys, and a malformed file must keep the previous state.
// The value must be followed by a delimiter, so "truer" is rejected.
bool ParseBypassFlagText(const std::string& text, bool* value);

}  // namespace librespatial
