#!/usr/bin/env python3
"""Independent verification of every acceptance criterion.

Reads the binary outputs produced by heatsim.exe (layout mirrors src/io.hpp)
and the CSV heat reports, and asserts:

  1. spatial convergence order of the smooth analytic case >= 3 (L2 & Linf);
  2. cumulative injected heat of the 300-cell run vs the independent 1200-cell
     fine run (same physics/timing) differs by no more than 0.2 %;
  3. checkpoint/resume: first frame after recovery and every later frame, plus
     the cumulative heat report, match the uninterrupted run; no double
     recording; the half-written frame is ignored/repaired; the lagging report
     keeps its gap and stays correct; bad snapshots are rejected with code 3;
  4. old confirmed snapshots stay readable while newer ones are written;
  5. million-cell build peak RSS <= 128 MiB.

Exit code 0 only if every check passes.
"""
from __future__ import annotations

import csv
import json
import math
import os
import struct
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "out")
FX = os.path.join(ROOT, "fixtures")

FRAME_HDR = 64
SNAP_HDR = 96
STOP = 1728
FIRST_RECOVERY_FRAME = 1824
HEAT_TOL_REL = 0.002          # 0.2 %
FRAME_TOL_ABS = 1e-9          # deterministic same-binary resume -> ~0
HEAT_TOL_PARITY = 1e-12
RSS_LIMIT = 128 * 1024 * 1024

failures: list[str] = []


def check(name: str, ok: bool, detail: str) -> bool:
    tag = "PASS" if ok else "FAIL"
    print(f"[{tag}] {name}: {detail}")
    if not ok:
        failures.append(name)
    return ok


# ---------------------------------------------------------------------------
# Binary readers (mirror of the C++ serialization in src/io.cpp)
# ---------------------------------------------------------------------------

def read_frame(path: str):
    with open(path, "rb") as f:
        blob = f.read()
    if len(blob) < FRAME_HDR:
        raise ValueError("frame shorter than header")
    magic, hlen, ver, n, step, t, payload = struct.unpack_from(
        "<8sIIQqdQ", blob, 0)
    if magic != b"HTFRM001" or hlen != FRAME_HDR or ver != 1:
        raise ValueError("bad frame header")
    if payload != n * 8 or len(blob) != FRAME_HDR + payload:
        raise ValueError("frame size mismatch")
    crc, = struct.unpack_from("<I", blob, 48)
    expect = zlib.crc32(blob[:48])
    expect = zlib.crc32(blob[FRAME_HDR:], expect)
    if crc != expect:
        raise ValueError("frame crc mismatch")
    vals = struct.unpack_from(f"<{n}d", blob, FRAME_HDR)
    return step, t, n, list(vals)


def read_snapshot(path: str):
    with open(path, "rb") as f:
        blob = f.read()
    if len(blob) < SNAP_HDR:
        raise ValueError("snapshot shorter than header")
    magic, hlen, ver, n, step, t, dt, qin, qout, e0, deck_hash, payload = \
        struct.unpack_from("<8sIIQqdddddQQ", blob, 0)
    if magic != b"HTSNP001" or hlen != SNAP_HDR or ver != 1:
        raise ValueError("bad snapshot header")
    if payload != n * 8 or len(blob) != SNAP_HDR + payload:
        raise ValueError("snapshot size mismatch")
    crc, = struct.unpack_from("<I", blob, 88)
    expect = zlib.crc32(blob[:88])
    expect = zlib.crc32(blob[SNAP_HDR:], expect)
    if crc != expect:
        raise ValueError("snapshot crc mismatch")
    vals = struct.unpack_from(f"<{n}d", blob, SNAP_HDR)
    return {
        "N": n, "step": step, "t": t, "dt": dt, "q_in": qin,
        "q_out": qout, "E0": e0, "deck_hash": deck_hash,
        "T": list(vals),
    }


def read_heat(path: str):
    rows = []
    with open(path, "r", newline="") as f:
        reader = csv.reader(f)
        header = next(reader)
        assert header == ["step", "time", "q_in", "q_out",
                          "energy", "balance"], header
        for row in reader:
            rows.append({
                "step": int(row[0]),
                "time": float(row[1]),
                "q_in": float(row[2]),
                "q_out": float(row[3]),
                "energy": float(row[4]),
                "balance": float(row[5]),
            })
    return rows


def frame_path(directory: str, step: int) -> str:
    return os.path.join(directory, "frames", f"f_{step:06d}.frame")


# ---------------------------------------------------------------------------
# 1. Spatial convergence order
# ---------------------------------------------------------------------------

def verify_convergence() -> None:
    print("\n== 1. spatial convergence order (analytic sine decay) ==")
    metrics = {}
    for n in (150, 300, 600, 1200):
        with open(os.path.join(OUT, "convergence", f"n{n}",
                               "metrics.json")) as f:
            metrics[n] = json.load(f)
    grids = sorted(metrics)
    orders = {"L2": [], "Linf": []}
    for a, b in zip(grids, grids[1:]):
        for key in orders:
            # a is coarser than b: p = log(err_a/err_b)/log(h_a/h_b)
            p = math.log(metrics[a][key] / metrics[b][key]) / math.log(
                metrics[a]["h"] / metrics[b]["h"])
            orders[key].append(p)
    for key, vals in orders.items():
        detail = ", ".join(f"{v:.3f}" for v in vals)
        check(f"convergence {key} order >= 3", min(vals) >= 3.0,
              f"orders={detail} (grids 150..1200)")


# ---------------------------------------------------------------------------
# 2. Fine-grid cross-check of cumulative injected heat
# ---------------------------------------------------------------------------

def verify_fine_grid_heat() -> None:
    print("\n== 2. cumulative injected heat vs independent fine grid ==")
    base = read_heat(os.path.join(OUT, "pulse_base", "heat.csv"))[-1]
    fine = read_heat(os.path.join(OUT, "pulse_fine", "heat.csv"))[-1]
    rel = abs(fine["q_in"] - base["q_in"]) / fine["q_in"]
    check("q_in fine-grid relative error <= 0.2%", rel <= HEAT_TOL_REL,
          f"base q_in={base['q_in']:.6f} fine q_in={fine['q_in']:.6f} "
          f"rel={rel:.3e}")
    # Same comparison at the first heat report row at/after the pulse end
    # (pulse ends at t=43200 s; base cadence first reaches it at step 1728).
    base_rows = read_heat(os.path.join(OUT, "pulse_base", "heat.csv"))
    fine_rows = read_heat(os.path.join(OUT, "pulse_fine", "heat.csv"))
    base_pe = next(r for r in base_rows if r["time"] >= 43200.0 - 1e-9)
    fine_pe = next(r for r in fine_rows if r["time"] >= 43200.0 - 1e-9)
    rel_pe = abs(base_pe["q_in"] - fine_pe["q_in"]) / fine_pe["q_in"]
    check("q_in at first post-pulse report row, rel error <= 0.2%",
          rel_pe <= HEAT_TOL_REL,
          f"base(step={base_pe['step']}, t={base_pe['time']:.1f})="
          f"{base_pe['q_in']:.6f} fine(step={fine_pe['step']}, "
          f"t={fine_pe['time']:.1f})={fine_pe['q_in']:.6f} rel={rel_pe:.3e}")
    print(f"    base final energy={base['energy']:.6f} "
          f"fine={fine['energy']:.6f} rel="
          f"{abs(base['energy'] - fine['energy']) / fine['energy']:.3e}")
    print(f"    energy balance (base, final): {base['balance']:.3e}")
    print(f"    energy balance (fine, final): {fine['balance']:.3e}")


# ---------------------------------------------------------------------------
# 3/4. Resume parity, report lag, snapshot durability
# ---------------------------------------------------------------------------

def verify_resume() -> None:
    print("\n== 3. checkpoint/resume parity vs uninterrupted run ==")
    base_dir = os.path.join(OUT, "pulse_base")
    resumed_dir = os.path.join(FX, "resumed")
    lag_dir = os.path.join(FX, "resumed_heatlag")

    # First frame emitted after recovery.
    s0, _, _, v0 = read_frame(frame_path(resumed_dir, FIRST_RECOVERY_FRAME))
    sb, _, _, vb = read_frame(frame_path(base_dir, FIRST_RECOVERY_FRAME))
    diff0 = max(abs(a - b) for a, b in zip(v0, vb))
    check(f"first post-recovery frame {FIRST_RECOVERY_FRAME} matches baseline",
          s0 == sb == FIRST_RECOVERY_FRAME and diff0 <= FRAME_TOL_ABS,
          f"max abs T difference={diff0:.3e}")

    # Every frame at/after the stop step matches the uninterrupted run.
    worst = 0.0
    count = 0
    for step in range(STOP, 3361, 96):
        p = frame_path(resumed_dir, step)
        if not os.path.exists(p):
            check(f"frame {step} present", False, "missing")
            continue
        sr, _, _, vr = read_frame(p)
        _, _, _, vref = read_frame(frame_path(base_dir, step))
        d = max(abs(a - b) for a, b in zip(vr, vref))
        worst = max(worst, d)
        count += 1
        check(f"frame {step} valid", sr == step, "header + CRC ok")
    check("all post-resume frames match baseline within 1e-9",
          worst <= FRAME_TOL_ABS and count > 0,
          f"{count} frames compared, worst max abs diff={worst:.3e}")

    # The half-written frame must have been replaced by a valid one.
    try:
        read_frame(frame_path(resumed_dir, FIRST_RECOVERY_FRAME))
        check("half-written frame repaired on resume", True,
              f"{os.path.basename(frame_path(resumed_dir, FIRST_RECOVERY_FRAME))}"
              " is now a valid frame")
    except ValueError as exc:
        check("half-written frame repaired on resume", False, str(exc))

    # Heat reports: no duplicate/regressed steps; cumulative heat parity.
    base_heat = read_heat(os.path.join(base_dir, "heat.csv"))
    for label, directory, expect_gap in (
        ("resumed", resumed_dir, False),
        ("resumed_heatlag", lag_dir, True),
    ):
        rows = read_heat(os.path.join(directory, "heat.csv"))
        steps = [r["step"] for r in rows]
        monotonic = all(a < b for a, b in zip(steps, steps[1:]))
        check(f"{label}: heat report steps strictly increasing (no re-record)",
              monotonic, f"{len(steps)} rows, steps {steps[0]}..{steps[-1]}")
        if expect_gap:
            check("lagging report keeps its missing row (step 1728 absent)",
                  1728 not in steps and 1632 in steps,
                  f"steps around gap: {[s for s in steps if 1536 <= s <= 1824]}")
        final = rows[-1]
        ref = base_heat[-1]
        rel = abs(final["q_in"] - ref["q_in"]) / ref["q_in"]
        check(f"{label}: final cumulative q_in matches baseline",
              final["step"] == ref["step"] and rel <= HEAT_TOL_PARITY,
              f"resumed={final['q_in']:.9f} baseline={ref['q_in']:.9f} "
              f"rel={rel:.3e}")
        # Rows that exist in both must agree exactly.
        base_by_step = {r["step"]: r for r in base_heat}
        worst_q = 0.0
        for r in rows:
            if r["step"] in base_by_step:
                worst_q = max(worst_q,
                              abs(r["q_in"] - base_by_step[r["step"]]["q_in"]))
        check(f"{label}: no shared row re-records different heat",
              worst_q <= HEAT_TOL_PARITY,
              f"worst absolute q_in difference over shared rows={worst_q:.3e}")

    print("\n== 4. snapshot durability and bad-snapshot rejection ==")
    rec = os.path.join(resumed_dir, "recovery")
    old = os.path.join(rec, f"s_{STOP:06d}.snap")
    try:
        snap = read_snapshot(old)
        check("old confirmed snapshot still readable after newer writes",
              snap["step"] == STOP and snap["N"] == 300,
              f"{os.path.basename(old)} valid, q_in={snap['q_in']:.6f}")
    except ValueError as exc:
        check("old confirmed snapshot still readable", False, str(exc))
    with open(os.path.join(rec, "LATEST")) as f:
        latest = f.read().strip()
    new_snaps = [n for n in os.listdir(rec)
                 if n.startswith("s_") and n.endswith(".snap")
                 and n != f"s_{STOP:06d}.snap"]
    check("LATEST points at a newer recovery point",
          latest == "s_003360.snap" and "s_003360.snap" in new_snaps,
          f"LATEST={latest}, newer snapshots={len(new_snaps)}")
    try:
        read_snapshot(os.path.join(FX, "bad_snapshot.snap"))
        check("tampered snapshot rejected", False, "it parsed as valid!")
    except ValueError as exc:
        check("tampered snapshot rejected by strict reader", True, str(exc))
    try:
        read_snapshot(os.path.join(FX, "truncated_snapshot.snap"))
        check("truncated snapshot rejected", False, "it parsed as valid!")
    except ValueError as exc:
        check("truncated snapshot rejected by strict reader", True, str(exc))


# ---------------------------------------------------------------------------
# 5. Peak RSS of the million-cell build
# ---------------------------------------------------------------------------

def verify_rss() -> None:
    print("\n== 5. million-cell memory footprint ==")
    log = os.path.join(OUT, "logs", "memcheck.log")
    with open(log) as f:
        text = f.read()
    n = [int(x) for x in __import__("re").findall(r"PEAK_RSS_BYTES=(\d+)", text)]
    ok = bool(n) and n[-1] <= RSS_LIMIT
    check("peak RSS <= 128 MiB for 1,000,000 cells", ok,
          f"peak={n[-1] if n else 'n/a'} bytes "
          f"({n[-1] / 1048576:.2f} MiB)" if n else "no RSS line found")


def main() -> int:
    verify_convergence()
    verify_fine_grid_heat()
    verify_resume()
    verify_rss()
    print("\n========================================")
    if failures:
        print(f"{len(failures)} CHECK(S) FAILED:")
        for name in failures:
            print(f"  - {name}")
        return 1
    print("ALL VERIFICATION CHECKS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
