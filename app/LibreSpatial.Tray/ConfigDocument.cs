// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
namespace LibreSpatial.Tray;

using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

/// <summary>
/// The file the effect reads at <c>%ProgramData%\LibreSpatial\config\config.json</c>.
/// Contract: docs/PLATFORM.md 5.1 - exactly two keys, camelCase, UTF-8 without BOM, the
/// scanner in the effect takes the first <c>bypass</c> key and the literal true/false.
/// </summary>
public sealed class ConfigDocument
{
    public const int KnownSchemaVersion = 1;
    public const string FileName = "config.json";

    private static readonly JsonSerializerOptions Options = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        DefaultIgnoreCondition = JsonIgnoreCondition.Never,
        WriteIndented = false,
    };

    [JsonPropertyName("schemaVersion")]
    public int SchemaVersion { get; init; } = KnownSchemaVersion;

    [JsonPropertyName("bypass")]
    public bool Bypass { get; init; }

    public static ConfigDocument Default => new() { SchemaVersion = KnownSchemaVersion, Bypass = false };

    /// <summary>Serialises without BOM and without a trailing newline, as the scanner expects.</summary>
    public byte[] ToBytes()
    {
        string json = JsonSerializer.Serialize(this, Options);
        return new UTF8Encoding(encoderShouldEmitUTF8Identifier: false).GetBytes(json);
    }

    /// <summary>
    /// Reads a document, or null when the file is absent. Throws <see cref="UnsupportedSchemaException"/>
    /// when the file was written by a newer tray (never downgrade it) and
    /// <see cref="JsonException"/> when it cannot be parsed.
    /// </summary>
    public static ConfigDocument? Read(string path)
    {
        if (!File.Exists(path))
        {
            return null;
        }

        byte[] bytes = File.ReadAllBytes(path);
        ConfigDocument? document = JsonSerializer.Deserialize<ConfigDocument>(bytes, Options)
            ?? throw new JsonException("config.json deserialised to null");
        if (document.SchemaVersion > KnownSchemaVersion)
        {
            throw new UnsupportedSchemaException(document.SchemaVersion);
        }

        return document;
    }
}

public sealed class UnsupportedSchemaException(int schemaVersion) : Exception(
    $"config.json has schemaVersion {schemaVersion}, newer than {ConfigDocument.KnownSchemaVersion}")
{
    public int SchemaVersion { get; } = schemaVersion;
}
