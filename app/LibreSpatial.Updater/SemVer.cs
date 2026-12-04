// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
using System.Globalization;

namespace LibreSpatial.Updater;

/// <summary>
/// Semantic version (semver 2.0) with the comparison rules the updater needs.
/// Build metadata is ignored for ordering, as the spec requires.
/// </summary>
public readonly struct SemVer : IComparable<SemVer>, IEquatable<SemVer>
{
    public int Major { get; }
    public int Minor { get; }
    public int Patch { get; }
    public string Prerelease { get; }

    public SemVer(int major, int minor, int patch, string prerelease = "")
    {
        Major = major;
        Minor = minor;
        Patch = patch;
        Prerelease = prerelease ?? "";
    }

    public bool IsPrerelease => Prerelease.Length > 0;

    public static bool TryParse(string? text, out SemVer version)
    {
        version = default;
        if (string.IsNullOrWhiteSpace(text))
            return false;

        var s = text.Trim();
        if (s.Length > 0 && (s[0] == 'v' || s[0] == 'V'))
            s = s.Substring(1);
        if (s.Length == 0)
            return false;

        // Drop build metadata: it never affects ordering.
        var plus = s.IndexOf('+');
        if (plus >= 0)
            s = s.Substring(0, plus);

        var prerelease = "";
        var dash = s.IndexOf('-');
        if (dash >= 0)
        {
            prerelease = s.Substring(dash + 1);
            s = s.Substring(0, dash);
            if (prerelease.Length == 0)
                return false;
        }

        var parts = s.Split('.');
        if (parts.Length is < 1 or > 3)
            return false;

        var numbers = new int[3];
        for (var i = 0; i < parts.Length; i++)
        {
            if (!int.TryParse(parts[i], NumberStyles.None, CultureInfo.InvariantCulture, out numbers[i]))
                return false;
        }

        version = new SemVer(numbers[0], numbers[1], numbers[2], prerelease);
        return true;
    }

    public static SemVer Parse(string text) =>
        TryParse(text, out var v) ? v : throw new FormatException($"not a version: {text}");

    public int CompareTo(SemVer other)
    {
        var c = Major.CompareTo(other.Major);
        if (c != 0) return c;
        c = Minor.CompareTo(other.Minor);
        if (c != 0) return c;
        c = Patch.CompareTo(other.Patch);
        if (c != 0) return c;

        // A release beats any prerelease of the same number.
        if (!IsPrerelease && !other.IsPrerelease) return 0;
        if (!IsPrerelease) return 1;
        if (!other.IsPrerelease) return -1;
        return ComparePrerelease(Prerelease, other.Prerelease);
    }

    private static int ComparePrerelease(string a, string b)
    {
        var left = a.Split('.');
        var right = b.Split('.');
        var count = Math.Max(left.Length, right.Length);
        for (var i = 0; i < count; i++)
        {
            if (i >= left.Length) return -1;   // fewer identifiers = lower
            if (i >= right.Length) return 1;

            var x = left[i];
            var y = right[i];
            var xNum = int.TryParse(x, NumberStyles.None, CultureInfo.InvariantCulture, out var xn);
            var yNum = int.TryParse(y, NumberStyles.None, CultureInfo.InvariantCulture, out var yn);

            if (xNum && yNum)
            {
                if (xn != yn) return xn.CompareTo(yn);
            }
            else if (xNum)
            {
                return -1;                      // numeric < alphanumeric
            }
            else if (yNum)
            {
                return 1;
            }
            else
            {
                var c = string.CompareOrdinal(x, y);
                if (c != 0) return c < 0 ? -1 : 1;
            }
        }
        return 0;
    }

    public bool Equals(SemVer other) => CompareTo(other) == 0;
    public override bool Equals(object? obj) => obj is SemVer v && Equals(v);
    public override int GetHashCode() => HashCode.Combine(Major, Minor, Patch, Prerelease);
    public override string ToString() =>
        IsPrerelease
            ? $"{Major}.{Minor}.{Patch}-{Prerelease}"
            : $"{Major}.{Minor}.{Patch}";

    public static bool operator <(SemVer a, SemVer b) => a.CompareTo(b) < 0;
    public static bool operator >(SemVer a, SemVer b) => a.CompareTo(b) > 0;
    public static bool operator <=(SemVer a, SemVer b) => a.CompareTo(b) <= 0;
    public static bool operator >=(SemVer a, SemVer b) => a.CompareTo(b) >= 0;
    public static bool operator ==(SemVer a, SemVer b) => a.Equals(b);
    public static bool operator !=(SemVer a, SemVer b) => !a.Equals(b);
}
