// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
namespace LibreSpatial.Tray;

/// <summary>
/// Writes a small tray document the way both files require: create the folder, write a
/// temporary file beside the target and swap it in, retrying a sharing violation briefly.
/// </summary>
internal static class AtomicFile
{
    private const int ReplaceAttempts = 3;
    private const int ReplaceDelayMs = 50;

    internal static void Write(string path, byte[] bytes)
    {
        string directory = Path.GetDirectoryName(path)
            ?? throw new IOException("path has no directory");
        Directory.CreateDirectory(directory);

        string temporary = path + ".tmp";
        File.WriteAllBytes(temporary, bytes);

        for (int attempt = 1; ; attempt++)
        {
            try
            {
                if (File.Exists(path))
                {
                    File.Replace(temporary, path, destinationBackupFileName: null);
                }
                else
                {
                    File.Move(temporary, path);
                }

                return;
            }
            catch (IOException) when (attempt < ReplaceAttempts)
            {
                Thread.Sleep(ReplaceDelayMs);
            }
            catch (IOException)
            {
                TryDelete(temporary);
                throw;
            }
            catch (UnauthorizedAccessException)
            {
                TryDelete(temporary);
                throw;
            }
        }
    }

    private static void TryDelete(string path)
    {
        try
        {
            File.Delete(path);
        }
        catch (IOException)
        {
        }
        catch (UnauthorizedAccessException)
        {
        }
    }
}
