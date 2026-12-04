// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
namespace LibreSpatial.Tray;

using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

/// <summary>
/// <c>%LOCALAPPDATA%\LibreSpatial\state.json</c>: which install result the tray has already
/// reported. Same rules as the configuration file - camelCase, UTF-8 without BOM, atomic replace.
/// </summary>
public sealed class UpdateStateDocument
{
    public const string FileName = "state.json";

    private static readonly JsonSerializerOptions Options = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        DefaultIgnoreCondition = JsonIgnoreCondition.Never,
        WriteIndented = false,
    };

    [JsonPropertyName("reportedResultPath")]
    public string? ReportedResultPath { get; init; }

    [JsonPropertyName("reportedResultWriteUtc")]
    public string? ReportedResultWriteUtc { get; init; }

    public byte[] ToBytes()
    {
        string json = JsonSerializer.Serialize(this, Options);
        return new UTF8Encoding(encoderShouldEmitUTF8Identifier: false).GetBytes(json);
    }

    /// <summary>Null when the file is absent or unreadable; a broken state file only costs one repeat.</summary>
    public static UpdateStateDocument? Read(string path)
    {
        if (!File.Exists(path))
        {
            return null;
        }

        try
        {
            return JsonSerializer.Deserialize<UpdateStateDocument>(File.ReadAllBytes(path), Options);
        }
        catch (Exception error) when (error is JsonException or IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }
}

public sealed class UpdateStateStore(string root)
{
    public string StatePath => Path.Combine(root, UpdateStateDocument.FileName);

    public UpdateStateDocument Load() => UpdateStateDocument.Read(StatePath) ?? new UpdateStateDocument();

    public bool Save(UpdateStateDocument document)
    {
        try
        {
            AtomicFile.Write(StatePath, document.ToBytes());
            return true;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return false;
        }
    }
}
