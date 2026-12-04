// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
using System.Security.Cryptography;
using System.Text;

namespace LibreSpatial.Updater;

/// <summary>
/// The digest that travels beside a downloaded package, and the open handle the hand-off
/// keeps on that package (review U5). The downloader writes the digest it verified; the
/// hand-off helper re-reads the bytes through a handle that denies write and delete, hashes
/// them again, and holds the handle until the installer exits - so the file that was
/// verified is the file that runs.
/// </summary>
public static class PackageIntegrity
{
    public const string DigestSuffix = ".sha256";
    private static readonly UTF8Encoding Utf8NoBom = new(encoderShouldEmitUTF8Identifier: false);

    public static string DigestPath(string packagePath) => packagePath + DigestSuffix;

    /// <summary>Record the digest the download verified, atomically, next to the package.</summary>
    public static void WriteDigest(string packagePath, string digest)
    {
        if (!Sha.Matches(digest, digest))
            throw new ArgumentException("not a SHA-256 digest: " + digest, nameof(digest));

        var path = DigestPath(packagePath);
        var temp = path + ".tmp";
        File.WriteAllText(temp, digest.ToLowerInvariant() + "\n", Utf8NoBom);
        File.Move(temp, path, overwrite: true);
    }

    /// <summary>A package held open and read-only for as long as the installer runs.</summary>
    public sealed class HeldPackage : IDisposable
    {
        private readonly FileStream _stream;

        internal HeldPackage(FileStream stream, string digest)
        {
            _stream = stream;
            Digest = digest;
        }

        public string Digest { get; }

        public void Dispose() => _stream.Dispose();
    }

    /// <summary>
    /// Open the package only when a recorded digest beside it matches the bytes actually
    /// on disk. The returned handle stays open, with write and delete denied, so another
    /// process cannot replace the package between this check and the installer start.
    /// </summary>
    public static bool TryOpenVerified(string packagePath, out HeldPackage? held, out string? error)
    {
        held = null;
        error = null;

        if (!File.Exists(packagePath))
        {
            error = "the package does not exist: " + packagePath;
            return false;
        }

        var digestPath = DigestPath(packagePath);
        if (!File.Exists(digestPath))
        {
            error = "the package has no recorded SHA-256 beside it; refusing to install unverified";
            return false;
        }

        string expected;
        try
        {
            expected = File.ReadAllText(digestPath, Utf8NoBom).Trim();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            error = "the recorded SHA-256 could not be read: " + ex.Message;
            return false;
        }

        if (!Sha.Matches(expected, expected))
        {
            error = "the recorded SHA-256 is not a digest: " + expected;
            return false;
        }

        FileStream stream;
        try
        {
            stream = new FileStream(packagePath, FileMode.Open, FileAccess.Read, FileShare.Read);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            error = "the package could not be opened: " + ex.Message;
            return false;
        }

        try
        {
            var actual = Convert.ToHexString(SHA256.HashData(stream)).ToLowerInvariant();
            stream.Position = 0;
            if (!Sha.Matches(expected, actual))
            {
                stream.Dispose();
                error = "SHA-256 mismatch: the package changed after it was verified";
                return false;
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            stream.Dispose();
            error = "the package could not be read: " + ex.Message;
            return false;
        }

        held = new HeldPackage(stream, expected);
        return true;
    }
}
