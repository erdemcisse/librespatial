// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
namespace LibreSpatial.Tray;

using System.Text.Json;

/// <summary>
/// Owns the bypass flag and the only code that writes <c>config.json</c>. No UI here, so the
/// whole contract is testable without a desktop.
/// </summary>
public sealed class TrayState
{
    private readonly string _configPath;

    public TrayState(string configPath)
    {
        _configPath = configPath;
        Bypass = ConfigDocument.Default.Bypass;
        LastError = null;
    }

    public bool Bypass { get; private set; }

    /// <summary>Null when the last load or save succeeded; otherwise the message shown to the user.</summary>
    public string? LastError { get; private set; }

    public string ConfigPath => _configPath;

    /// <summary>
    /// Reads the file, creating nothing. A missing file is the contract's "processing on"
    /// default; an unparsable or newer file keeps the effect's state and is reported, never
    /// overwritten.
    /// </summary>
    public bool Load()
    {
        try
        {
            ConfigDocument? document = ConfigDocument.Read(_configPath);
            Bypass = document?.Bypass ?? false;
            LastError = null;
            return true;
        }
        catch (Exception error) when (error is JsonException or UnsupportedSchemaException or IOException or UnauthorizedAccessException)
        {
            LastError = $"could not read {_configPath}: {error.Message}";
            return false;
        }
    }

    /// <summary>
    /// Sets the flag and writes it. The in-memory value only changes when the bytes reached the
    /// file, so a failed write never pretends the toggle worked.
    /// </summary>
    public bool SetBypass(bool bypass)
    {
        if (Bypass == bypass && LastError is null && File.Exists(_configPath))
        {
            return true;
        }

        try
        {
            // Never downgrade a file a newer tray wrote. An unparsable file is repaired by an
            // explicit toggle, which is the documented recovery path.
            try
            {
                _ = ConfigDocument.Read(_configPath);
            }
            catch (JsonException)
            {
            }

            Write(new ConfigDocument { SchemaVersion = ConfigDocument.KnownSchemaVersion, Bypass = bypass });
            Bypass = bypass;
            LastError = null;
            return true;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException or UnsupportedSchemaException)
        {
            LastError = $"could not write {_configPath}: {error.Message}";
            return false;
        }
    }

    /// <summary>Temp file beside the target, then replace - the rule every tray document shares.</summary>
    private void Write(ConfigDocument document) => AtomicFile.Write(_configPath, document.ToBytes());
}
