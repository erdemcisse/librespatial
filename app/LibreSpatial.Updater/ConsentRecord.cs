// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
using Microsoft.Win32;

namespace LibreSpatial.Updater;

/// <summary>
/// The owner's consent to install a package the platform has not signed, recorded
/// by the install script as a REG_SZ value (docs/INSTALL.md). Only its presence
/// counts; the text is the date the consent was given.
/// </summary>
public static class ConsentRecord
{
    public const string KeyPath = @"SOFTWARE\LibreSpatial";
    public const string ValueName = "ConsentUnsigned";

    public static bool HasValue(string? raw) => !string.IsNullOrWhiteSpace(raw);

    /// <summary>True when this machine carries a recorded consent; false otherwise.</summary>
    public static bool IsRecorded()
    {
        if (!OperatingSystem.IsWindows())
            return false;

        try
        {
            using var key = Registry.LocalMachine.OpenSubKey(KeyPath);
            return HasValue(key?.GetValue(ValueName) as string);
        }
        catch (Exception ex) when (ex is System.Security.SecurityException or UnauthorizedAccessException or IOException)
        {
            return false;
        }
    }
}
