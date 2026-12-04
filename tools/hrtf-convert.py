#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 the LibreSpatial contributors
"""Convert HRTF measurements into the .oshr container the engine reads.

Supported inputs
  kemar   MIT KEMAR .dat release (``elev<el>az<az>.dat``, 512 taps per ear, 44.1 kHz)
  sofa    AES69 SOFA file, via netCDF4 (``pip install netCDF4``)

What it does beyond copying samples
  * resamples to the endpoint rate the engine will run at (Lanczos, 64-lobe)
  * removes the leading measurement delay measured by an onset threshold, so the
    convolver does not spend the latency budget on silence
  * writes provenance (set name, author, licence, attribution, conversion chain) into the
    container, so a shipped set can always be traced back

Examples
  hrtf-convert.py kemar --dir <kemar-dir> --rate 48000 --out build/sadie/../kemar-48000.oshr
  hrtf-convert.py sofa  --in SADIE_II.sofa --rate 48000 --out sadie2-48000.oshr \
      --licence Apache-2.0 --attribution "SADIE II, University of York"
  hrtf-convert.py --selftest
  hrtf-convert.py --verify some.oshr
"""

from __future__ import annotations

import argparse
import json
import math
import re
import shutil
import struct
import sys
import tempfile
from pathlib import Path

try:
    import numpy as np
except ImportError:  # pragma: no cover - numpy is a documented requirement
    np = None

MAGIC = b"OSHR"
VERSION = 1
CHANNELS = 2
MAX_TAPS = 4096
HEADER = struct.Struct("<4sHHHHIIII")  # 28 bytes: magic, ver, ch, taps, rsv, rate, pos, meta, crc


def fnv1a(data: bytes, seed: int = 2166136261) -> int:
    h = seed
    for byte in data:
        h = ((h ^ byte) * 16777619) & 0xFFFFFFFF
    return h


def find_onset(hrirs, channels: int, ir_len: int, threshold: float = 0.05) -> int:
    peak = max(abs(v) for v in hrirs)
    if peak <= 0.0:
        return 0
    limit = peak * threshold
    for n in range(ir_len):
        for c in range(channels):
            if abs(hrirs[c * ir_len + n]) >= limit:
                return n
    return 0


def align_onset(hrirs, channels: int, ir_len: int, lag: int):
    if lag <= 0:
        return hrirs
    out = []
    for c in range(channels):
        row = hrirs[c * ir_len : (c + 1) * ir_len]
        out.extend(row[lag:] + [0.0] * lag)
    return out


def lanczos_resample(signal, src_rate: int, dst_rate: int, lobes: int = 16):
    """Band-limited resampling of one HRIR; keeps the onset where it is."""
    if src_rate == dst_rate:
        return list(signal)
    import math

    ratio = dst_rate / src_rate
    out_len = int(round(len(signal) * ratio))
    out = [0.0] * out_len
    for i in range(out_len):
        center = i / ratio
        lo = max(0, int(math.floor(center)) - lobes)
        hi = min(len(signal), int(math.ceil(center)) + lobes + 1)
        acc = 0.0
        wsum = 0.0
        for j in range(lo, hi):
            x = center - j
            if abs(x) < 1e-9:
                w = 1.0
            elif abs(x) >= lobes:
                w = 0.0
            else:
                w = (lobes * math.sin(math.pi * x) * math.sin(math.pi * x / lobes)) / (
                    math.pi * math.pi * x * x
                )
            acc += signal[j] * w
            wsum += w
        out[i] = acc / wsum if wsum else 0.0
    return out


def normalise_level(hrirs, channels: int, ir_len: int, target_db: float = -3.0):
    energy = sum(v * v for v in hrirs)
    if energy <= 0.0:
        return hrirs
    gain = (10.0 ** (target_db / 20.0)) / (energy ** 0.5)
    return [v * gain for v in hrirs]


def write_oshr(path: Path, *, sample_rate: int, positions, metadata: dict) -> None:
    if not positions:
        raise SystemExit("no positions to write")
    ir_len = len(positions[0]["hrirs"]) // CHANNELS
    if ir_len <= 0 or ir_len > MAX_TAPS:
        raise SystemExit(f"ir_len {ir_len} out of range")
    for p in positions:
        if len(p["hrirs"]) != CHANNELS * ir_len:
            raise SystemExit("ragged HRIR length across positions")

    payload = bytearray()
    for p in positions:
        payload += struct.pack("<ff", float(p["azimuth"]), float(p["elevation"]))
        payload += struct.pack(f"<{CHANNELS * ir_len}f", *[float(v) for v in p["hrirs"]])

    meta = json.dumps(metadata, ensure_ascii=False, sort_keys=True).encode("utf-8")
    checksum = fnv1a(bytes(payload))
    checksum = fnv1a(meta, checksum)
    header = HEADER.pack(MAGIC, VERSION, CHANNELS, ir_len, 0, sample_rate, len(positions), len(meta), checksum)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(header + payload + meta)


def read_oshr(path: Path):
    raw = path.read_bytes()
    if len(raw) < HEADER.size:
        raise SystemExit("truncated header")
    magic, ver, ch, taps, _rsv, rate, positions, meta_len, checksum = HEADER.unpack_from(raw, 0)
    if magic != MAGIC or ver != VERSION or ch != CHANNELS:
        raise SystemExit("unsupported container")
    per_position = 8 + CHANNELS * taps * 4
    payload_len = positions * per_position
    if HEADER.size + payload_len + meta_len != len(raw):
        raise SystemExit("size mismatch")
    payload = raw[HEADER.size : HEADER.size + payload_len]
    meta = raw[HEADER.size + payload_len :]
    check = fnv1a(payload)
    check = fnv1a(meta, check)
    if check != checksum:
        raise SystemExit("checksum mismatch")
    out = []
    off = 0
    for _ in range(positions):
        az, el = struct.unpack_from("<ff", payload, off)
        off += 8
        hrirs = list(struct.unpack_from(f"<{CHANNELS * taps}f", payload, off))
        off += CHANNELS * taps * 4
        out.append({"azimuth": az, "elevation": el, "hrirs": hrirs})
    return {"sample_rate": rate, "ir_len": taps, "positions": out, "metadata": json.loads(meta)}


KEMAR_NAME = re.compile(r"elev(?P<el>-?\d+)az(?P<az>-?\d+)", re.IGNORECASE)


def load_kemar(directory: Path, rate: int):
    if np is None:
        raise SystemExit("numpy is required for the KEMAR path")
    files = sorted(directory.glob("*.dat"))
    if not files:
        raise SystemExit(f"no .dat files in {directory}")
    # KEMAR measures one ear per file, so a binaural position is built from two files of the
    # same ear: the data set's documentation gives the left ear at azimuth a and the right ear
    # at 360 - a (0 deg elevation: left ``L0e045a.dat'', right ``L0e315a.dat'' for a source 45
    # deg to the right). File-name azimuths count degrees to the right of the head, the same
    # sign as the container, so only the mirror is applied - an ear is never duplicated.
    measured = {}
    for f in files:
        m = KEMAR_NAME.search(f.name)
        if not m:
            continue
        values = [float(line) for line in f.read_text().split() if line.strip()]
        if len(values) != 512:
            print(f"  skip {f.name}: {len(values)} taps", file=sys.stderr)
            continue
        elevation = int(m.group("el"))
        azimuth = int(m.group("az")) % 360
        measured[(elevation, azimuth)] = lanczos_resample(values, 44100, rate)
    if not measured:
        raise SystemExit("no usable KEMAR files")
    positions = []
    unpaired = 0
    for (elevation, azimuth), left in sorted(measured.items()):
        right = measured.get((elevation, (360 - azimuth) % 360))
        if right is None:
            unpaired += 1
            continue
        pair = left + right
        # One onset for both ears, as the renderer does it: the common measurement delay is
        # removed, the interaural time difference the two files carry stays.
        lag = find_onset(pair, CHANNELS, len(left))
        pair = align_onset(pair, CHANNELS, len(left), lag)
        positions.append({
            "azimuth": float(azimuth if azimuth <= 180 else azimuth - 360),
            "elevation": float(elevation),
            "hrirs": normalise_level(pair, CHANNELS, len(left)),
        })
    if unpaired:
        print(f"  {unpaired} KEMAR position(s) dropped: no mirrored file at 360-a", file=sys.stderr)
    if not positions:
        raise SystemExit("no usable KEMAR files")
    return positions, len(positions[0]["hrirs"]) // CHANNELS, {"onset_lag_removed": True}


def sofa_azimuth_to_oshr(azimuth_deg: float) -> float:
    """SOFA SourcePosition azimuth (counter-clockwise, + is left) -> container (+ is right).

    The result lies in (-180, 180]; 180 (straight behind) stays 180.
    """
    wrapped = (float(azimuth_deg) + 180.0) % 360.0 - 180.0   # [-180, 180), + is left
    return 180.0 if wrapped == -180.0 else 0.0 - wrapped


def load_sofa(path: Path, rate: int):
    try:
        import netCDF4  # noqa: F401
    except ImportError:
        raise SystemExit("SOFA import needs netCDF4: pip install netCDF4") from None
    import netCDF4

    ds = netCDF4.Dataset(path)
    try:
        ir = ds.variables["Data.IR"][:]
        positions = ds.variables["SourcePosition"][:]
        rate_in = int(ds.variables["Data.SamplingRate"][0])
    finally:
        ds.close()

    out = []
    for i in range(ir.shape[0]):
        taps = ir[i].filled(0.0) if hasattr(ir[i], "filled") else ir[i]
        left = lanczos_resample([float(v) for v in taps[:, 0]], rate_in, rate)
        right = lanczos_resample([float(v) for v in taps[:, 1]], rate_in, rate)
        hrirs = align_onset(left + right, CHANNELS, len(left), find_onset(left + right, CHANNELS, len(left)))
        out.append({"azimuth": sofa_azimuth_to_oshr(positions[i][0]), "elevation": float(positions[i][1]),
                    "hrirs": normalise_level(hrirs, CHANNELS, len(left))})
    if not out:
        raise SystemExit("no positions in SOFA file")
    return out, len(out[0]["hrirs"]) // CHANNELS, {"source_rate": rate_in}


# Procedural HRIR set for --emit: Woodworth's spherical-head delay, a 6 dB shadow and one
# reflection. No measured data, so it is Apache-2.0 and can be regenerated anywhere; the
# C++ tests use the same maths so a container written here is checked against fixed
# numbers, not against whatever this script computed last.
HEAD_RADIUS_M = 0.0875
SPEED_OF_SOUND = 343.0
MEASUREMENT_LAG = 30      # samples of common leading delay, as a real measurement has
EMIT_TAPS = 128
EMIT_LAYOUT_71 = [("FL", -30.0), ("FR", 30.0), ("FC", 0.0), ("BL", -135.0),
                  ("BR", 135.0), ("SL", -90.0), ("SR", 90.0)]


def woodworth_itd_samples(azimuth_deg: float, rate: int) -> int:
    """Magnitude of the interaural time difference, in samples (0 at front, max at 90)."""
    theta = min(abs(azimuth_deg), 90.0) * math.pi / 180.0
    return int(round((HEAD_RADIUS_M / SPEED_OF_SOUND) * (theta + math.sin(theta)) * rate))


def synthetic_hrir(azimuth_deg: float, rate: int):
    """Interleaved [left, right] HRIR for one direction, with the measurement lag in."""
    itd = woodworth_itd_samples(azimuth_deg, rate)
    left = [0.0] * EMIT_TAPS
    right = [0.0] * EMIT_TAPS
    near_is_left = azimuth_deg <= 0.0
    for ear, near in ((left, near_is_left), (right, not near_is_left)):
        lag = MEASUREMENT_LAG if near else MEASUREMENT_LAG + itd
        gain = 1.0 if near else 0.5          # 6 dB head shadow on the far ear
        ear[lag] += gain
        ear[lag + 24] += 0.25 * gain         # one reflection half a millisecond later
    return left + right


def emit_positions(layout: str, rate: int):
    """Positions written by --emit. Stereo keeps the original five-direction set."""
    if layout == "7.1":
        return [{"azimuth": az, "elevation": 0.0, "hrirs": synthetic_hrir(az, rate)}
                for _, az in EMIT_LAYOUT_71]
    return [{"azimuth": float(i * 45 - 90), "elevation": 0.0,
             "hrirs": [float(((i + j) % 5) - 2) * 0.05 for j in range(2 * 64)]} for i in range(5)]


def selftest() -> int:
    if np is None:
        print("numpy missing; selftest still runs (pure-python paths only)")
    tmp = Path("oshr_selftest.oshr")
    positions = []
    for i in range(3):
        positions.append({
            "azimuth": i * 30.0 - 30.0,
            "elevation": 0.0,
            "hrirs": [float((j + i) % 7 - 3) * 0.01 for j in range(2 * 128)],
        })
    meta = {"name": "selftest", "licence": "Apache-2.0", "author": "hrtf-convert selftest"}
    write_oshr(tmp, sample_rate=48000, positions=positions, metadata=meta)
    back = read_oshr(tmp)
    ok = True

    def gate(cond, label, detail=""):
        nonlocal ok
        print(f"{'PASS' if cond else 'FAIL'} {label} {detail}")
        ok = ok and cond

    def f32(v):
        return struct.unpack("<f", struct.pack("<f", v))[0]

    gate(back["sample_rate"] == 48000, "header: sample rate", back["sample_rate"])
    gate(back["ir_len"] == 128, "header: ir_len", back["ir_len"])
    gate(len(back["positions"]) == 3, "header: positions", len(back["positions"]))
    # the container is float32, so compare against the quantised source values
    worst = max(abs(f32(a) - b) for p, q in zip(positions, back["positions"])
                for a, b in zip(p["hrirs"], q["hrirs"]))
    gate(worst == 0.0, "payload: float32 bit-exact", worst)
    gate(back["metadata"]["licence"] == "Apache-2.0", "metadata: restored", "")

    raw = bytearray(tmp.read_bytes())
    raw[60] ^= 0xFF
    tmp.write_bytes(bytes(raw))
    try:
        read_oshr(tmp)
        gate(False, "corruption: rejected", "ACCEPTED (bug)")
    except SystemExit as exc:
        gate("checksum" in str(exc), "corruption: rejected", str(exc))
    # --emit --layout 7.1: procedural set, Woodworth delay, onset alignment
    seven = [{"azimuth": az, "elevation": 0.0, "hrirs": synthetic_hrir(az, 48000)}
             for _, az in EMIT_LAYOUT_71]
    gate(len(seven) == 7, "emit 7.1: seven speaker directions", len(seven))
    azimuths = [p["azimuth"] for p in seven]
    gate(azimuths == [-30.0, 30.0, 0.0, -135.0, 135.0, -90.0, 90.0], "emit 7.1: azimuths", azimuths)
    gate(woodworth_itd_samples(90.0, 48000) == 31, "woodworth: 90 deg is 31 samples",
         woodworth_itd_samples(90.0, 48000))
    gate(woodworth_itd_samples(30.0, 48000) == 13, "woodworth: 30 deg is 13 samples",
         woodworth_itd_samples(30.0, 48000))
    sl = list(seven[5]["hrirs"])
    near_lag = find_onset(sl[:EMIT_TAPS], 1, EMIT_TAPS)
    gate(near_lag == MEASUREMENT_LAG, "emit 7.1: the file carries the measurement lag", near_lag)
    far_lag = find_onset(sl[EMIT_TAPS:], 1, EMIT_TAPS)
    gate(far_lag - near_lag == 31, "emit 7.1: the ITD is in the file", far_lag - near_lag)
    sl = align_onset(sl, 2, EMIT_TAPS, near_lag)
    gate(find_onset(sl[:EMIT_TAPS], 1, EMIT_TAPS) == 0, "emit 7.1: align_onset removes the lag",
         find_onset(sl[:EMIT_TAPS], 1, EMIT_TAPS))
    gate(find_onset(sl[EMIT_TAPS:], 1, EMIT_TAPS) == 31, "emit 7.1: align_onset keeps the ITD",
         find_onset(sl[EMIT_TAPS:], 1, EMIT_TAPS))
    # Review R5: SOFA positions are counter-clockwise (+ is left, 0..360); the container
    # says + is right, 0 is front. The loader must convert, or a measured set renders mirrored.
    for sofa_az, want in ((0.0, 0.0), (30.0, -30.0), (90.0, -90.0), (270.0, 90.0),
                          (330.0, 30.0), (180.0, 180.0), (-30.0, 30.0)):
        got = sofa_azimuth_to_oshr(sofa_az)
        gate(got == want, f"sofa azimuth {sofa_az} -> container {want}", got)
    # Review R6: the KEMAR path must mirror one ear into the other. A single-ear file at
    # +90 deg carries the far-ear delay and the one at -90 deg the near-ear delay, so a pair
    # built from the documented identity (left at a, right at 360-a of the same ear) has a
    # real ITD; duplicating one aligned ear makes every direction diotic.
    kemar = Path(tempfile.mkdtemp(prefix="kemar-selftest-"))
    for name, lag in (("elev0az90.dat", 50), ("elev0az0.dat", 40), ("elev0az270.dat", 30)):
        (kemar / name).write_text("\n".join("1.0" if i == lag else "0.0" for i in range(512)))
    try:
        kemar_positions, kemar_taps, _ = load_kemar(kemar, 44100)
    finally:
        shutil.rmtree(kemar, ignore_errors=True)
    by_az = {round(p["azimuth"]): p for p in kemar_positions}

    def kemar_ear(p, ear):
        return p["hrirs"][ear * kemar_taps : (ear + 1) * kemar_taps]

    def kemar_itd(p):
        return find_onset(kemar_ear(p, 0), 1, kemar_taps) - find_onset(kemar_ear(p, 1), 1, kemar_taps)

    sides = [by_az[k] for k in (90, -90) if k in by_az]
    gate(len(sides) == 2 and all(kemar_ear(p, 0) != kemar_ear(p, 1) for p in sides),
         "kemar: the pair at +-90 deg is not one ear duplicated", len(sides))
    gate(0 in by_az and kemar_itd(by_az[0]) == 0, "kemar: the front pair is symmetric",
         kemar_itd(by_az[0]) if 0 in by_az else "missing")
    gate(90 in by_az and kemar_itd(by_az[90]) >= 10, "kemar: +90 deg left ear arrives later",
         kemar_itd(by_az[90]) if 90 in by_az else "missing")
    gate(-90 in by_az and kemar_itd(by_az[-90]) <= -10, "kemar: -90 deg left ear arrives earlier",
         kemar_itd(by_az[-90]) if -90 in by_az else "missing")
    tmp.unlink()
    print("== selftest", "passed" if ok else "FAILED", "==")
    return 0 if ok else 1


def main(argv) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", nargs="?", choices=["kemar", "sofa"])
    ap.add_argument("--dir")
    ap.add_argument("--in", dest="inp")
    ap.add_argument("--out")
    ap.add_argument("--rate", type=int, default=48000)
    ap.add_argument("--name", default="unknown")
    ap.add_argument("--licence", default="unknown")
    ap.add_argument("--attribution", default="")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--emit", help="write a synthetic set to this path and exit (interop check)")
    ap.add_argument("--layout", choices=["stereo", "7.1"], default="stereo",
                    help="direction set for --emit: five front arcs, or the seven 7.1 speakers")
    ap.add_argument("--verify")
    args = ap.parse_args(argv)

    if args.selftest:
        return selftest()
    if args.emit:
        positions = emit_positions(args.layout, args.rate)
        write_oshr(Path(args.emit), sample_rate=args.rate, positions=positions,
                   metadata={"name": f"procedural-{args.layout}", "licence": "Apache-2.0",
                             "author": "hrtf-convert --emit",
                             "method": "Woodworth ITD, 6 dB shadow, one reflection"})
        print(f"wrote {args.emit}: {len(positions)} positions at {args.rate} Hz")
        return 0
    if args.verify:
        target = Path(args.verify)
        if not target.exists():
            print(f"no such file: {target}", file=sys.stderr)
            return 2
        info = read_oshr(target)
        print(f"rate={info['sample_rate']} ir_len={info['ir_len']} positions={len(info['positions'])}")
        print(json.dumps(info["metadata"], indent=2, sort_keys=True))
        return 0
    if not args.mode or not args.out:
        ap.error("mode and --out are required (or use --selftest / --verify)")

    if args.mode == "kemar":
        if not args.dir:
            ap.error("kemar needs --dir")
        positions, taps, extra = load_kemar(Path(args.dir), args.rate)
    else:
        if not args.inp:
            ap.error("sofa needs --in")
        positions, taps, extra = load_sofa(Path(args.inp), args.rate)

    metadata = {
        "name": args.name,
        "licence": args.licence,
        "attribution": args.attribution,
        "conversion": {"tool": "hrtf-convert.py", "version": 1, "target_rate": args.rate, **extra},
    }
    write_oshr(Path(args.out), sample_rate=args.rate, positions=positions, metadata=metadata)
    print(f"wrote {args.out}: {len(positions)} positions, {taps} taps, {args.rate} Hz")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
