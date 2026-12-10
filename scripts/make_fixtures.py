#!/usr/bin/env python3
"""Build every failure/corruption fixture by truncating or tampering with
outputs of one local interrupted run. Nothing here is hand-crafted:

  out/interrupted            produced by heatsim --stop-after-steps 1728
                             (a planned stop right after the pulse window;
                              pulse ends at step 1680)
  out/pulse_base             uninterrupted reference run

Fixtures written under fixtures/:
  interrupted/               accepted run + one half-written frame f_001824
  interrupted_heatlag/       accepted run whose heat report lags one frame
  resumed/                   copy of interrupted/ used as the resume target
  resumed_heatlag/           copy of interrupted_heatlag/ used as resume target
  asan_resumed/              copy for the AddressSanitizer resume case
  bad_snapshot.snap          CRC-broken copy of s_001728.snap (byte flipped)
  truncated_snapshot.snap    header-only cut of s_001728.snap
  truncated_deck.in          cut-off copy of the pulse input deck

Run AFTER: run_checks.bat has created out/interrupted and out/pulse_base.
"""
from __future__ import annotations

import os
import shutil

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "out")
FX = os.path.join(ROOT, "fixtures")

STOP = 1728            # snapshot step of the interrupted run
NEXT_FRAME = 1824      # first frame the resumed run should emit
SNAP = f"s_{STOP:06d}.snap"
HALF = f"f_{NEXT_FRAME:06d}.frame"


def reset_fixtures() -> None:
    if os.path.isdir(FX):
        shutil.rmtree(FX)
    os.makedirs(FX)


def copy_run(src: str, dst: str) -> None:
    shutil.copytree(os.path.join(OUT, src), os.path.join(FX, dst))
    print(f"[fixture] {dst} <- out/{src}")


def main() -> None:
    interrupted = os.path.join(OUT, "interrupted")
    base = os.path.join(OUT, "pulse_base")
    for must in (
        os.path.join(interrupted, "recovery", SNAP),
        os.path.join(interrupted, "recovery", "LATEST"),
        os.path.join(base, "frames", HALF),
    ):
        if not os.path.exists(must):
            raise SystemExit(
                f"missing prerequisite {must}; run the interrupted and "
                "baseline cases first (see run_checks.bat)")

    reset_fixtures()

    # 1. Interrupted run with an extra half-written frame (crash while the
    #    next frame was being flushed: truncated payload, still *.frame).
    copy_run("interrupted", "interrupted")
    good_frame = os.path.join(base, "frames", HALF)
    with open(good_frame, "rb") as f:
        data = f.read()
    half_path = os.path.join(FX, "interrupted", "frames", HALF)
    with open(half_path, "wb") as f:
        f.write(data[: len(data) // 2])
    print(f"[fixture] half-written frame {HALF} "
          f"({len(data)} -> {len(data) // 2} bytes)")

    # 2. Interrupted run whose heat report lags one frame (last row dropped).
    copy_run("interrupted", "interrupted_heatlag")
    heat = os.path.join(FX, "interrupted_heatlag", "heat.csv")
    with open(heat, "r", newline="") as f:
        lines = f.readlines()
    dropped = lines[-1].strip()
    with open(heat, "w", newline="\n") as f:
        f.writelines(lines[:-1])
    print(f"[fixture] heat report lagging one frame; dropped row: {dropped}")

    # 3. Resume target directories (resume writes into these in place).
    shutil.copytree(os.path.join(FX, "interrupted"),
                    os.path.join(FX, "resumed"))
    shutil.copytree(os.path.join(FX, "interrupted_heatlag"),
                    os.path.join(FX, "resumed_heatlag"))
    shutil.copytree(os.path.join(FX, "interrupted"),
                    os.path.join(FX, "asan_resumed"))
    print("[fixture] resumed / resumed_heatlag / asan_resumed prepared")

    # 4. Bad snapshot: one payload byte flipped (CRC and state both broken).
    snap_src = os.path.join(interrupted, "recovery", SNAP)
    with open(snap_src, "rb") as f:
        blob = bytearray(f.read())
    blob[100] ^= 0xFF
    with open(os.path.join(FX, "bad_snapshot.snap"), "wb") as f:
        f.write(blob)
    print("[fixture] bad_snapshot.snap (payload byte 100 flipped)")

    # 5. Truncated snapshot: cut inside the header+payload.
    with open(snap_src, "rb") as f:
        blob = f.read()
    with open(os.path.join(FX, "truncated_snapshot.snap"), "wb") as f:
        f.write(blob[:100])
    print("[fixture] truncated_snapshot.snap (first 100 bytes only)")

    # 6. Half-written input deck (cut mid-file).
    deck = os.path.join(ROOT, "inputs", "pulse_base.in")
    with open(deck, "rb") as f:
        deck_blob = f.read()
    with open(os.path.join(FX, "truncated_deck.in"), "wb") as f:
        f.write(deck_blob[: int(len(deck_blob) * 0.6)])
    print("[fixture] truncated_deck.in (60% of the real deck)")

    print("[fixture] done")


if __name__ == "__main__":
    main()
