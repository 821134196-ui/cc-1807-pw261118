#!/usr/bin/env python3
"""Generate every input deck used by the verification campaign.

All decks are plain text 'key = value' files parsed by heatsim.exe.
Two physical scenarios are emitted:

1. convergence_n*.in - homogeneous 1-D soil column, zero end temperatures,
   sinusoidal initial value (mode 8). An exact Fourier-mode solution exists,
   so the spatial convergence order can be measured on four grids.

2. pulse_base.in / pulse_fine.in - the two-layer column (interface at L/3),
   zero initial temperature, zero right-end temperature, a rectangular heat
   pulse q=45 W/m^2 opened at the left face for the first half of the run.
   pulse_fine.in uses the same physics and timing on a 4x finer grid and is
   the independent reference for cumulative injected heat.

Run:  python scripts/gen_inputs.py
"""
from __future__ import annotations

import os
import textwrap

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
IN_DIR = os.path.join(ROOT, "inputs")

L = 3.0
T_END = 86400.0  # one day
PULSE_T_OFF = T_END / 2.0  # pulse ends at the midpoint (step 1680 on base)


def write_deck(name: str, text: str) -> None:
    path = os.path.join(IN_DIR, name)
    with open(path, "w", newline="\n") as f:
        f.write(textwrap.dedent(text).lstrip())
    print(f"[gen] {os.path.relpath(path, ROOT)}")


def convergence_deck(n: int) -> str:
    return f"""\
    # Homogeneous column; zero Dirichlet ends; sine(mode 8) initial value.
    # Exact: T = amp*sin(m*pi*x/L)*exp(-alpha*(m*pi/L)^2*t)
    L = {L}
    N = {n}
    t_end = 4000.0
    cfl = 0.25
    k1 = 1.4
    rho1 = 1600.0
    cp1 = 900.0
    k2 = 1.4
    rho2 = 1600.0
    cp2 = 900.0
    bc_left = dirichlet
    bc_right = dirichlet
    tb_left = 0.0
    tb_right = 0.0
    init = sine
    init_amp = 1.0
    init_mode = 8
    scheme = fd4
    pulse_q = 0.0
    pulse_t_on = 0.0
    pulse_t_off = 0.0
    frame_every = 1000000
    snap_every = 1000000
    analytic = sine_decay
    """


def pulse_deck(name: str, n: int) -> str:
    return f"""\
    # Two-layer 1-D soil column, interface at L/3 = 1.0 m.
    # Layer 1 (left, sandy loam): k=1.4 rho=1600 cp=900
    # Layer 2 (right, clay):       k=0.9 rho=1800 cp=1000
    # Left face: rectangular pulse 45 W/m^2 for [0, 43200 s), insulated after.
    # Right face: zero Dirichlet temperature throughout.
    L = {L}
    N = {n}
    t_end = {T_END}
    cfl = 0.25
    k1 = 1.4
    rho1 = 1600.0
    cp1 = 900.0
    k2 = 0.9
    rho2 = 1800.0
    cp2 = 1000.0
    bc_left = flux
    bc_right = dirichlet
    tb_left = 0.0
    tb_right = 0.0
    init = zero
    init_amp = 0.0
    init_mode = 1
    scheme = fv2
    pulse_q = 45.0
    pulse_t_on = 0.0
    pulse_t_off = {PULSE_T_OFF}
    frame_every = 96
    snap_every = 288
    analytic = none
    """


def main() -> None:
    os.makedirs(IN_DIR, exist_ok=True)
    for n in (150, 300, 600, 1200):
        write_deck(f"convergence_n{n}.in", convergence_deck(n))
    write_deck("pulse_base.in", pulse_deck("base", 300))
    write_deck("pulse_fine.in", pulse_deck("fine", 1200))
    print("[gen] done")


if __name__ == "__main__":
    main()
