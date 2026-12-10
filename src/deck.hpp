#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace ht {

enum class BCKind { Flux, Dirichlet };
enum class InitKind { Zero, Sine };
enum class Scheme { FV2, FD4 };

// Parsed input deck. All physical quantities are SI:
//   L [m], k [W/(m K)], rho [kg/m^3], cp [J/(kg K)],
//   q [W/m^2] (heat flux into the column at the left face), t [s].
struct Deck {
    double L = 3.0;
    long long N = 300;          // number of finite-volume cells; N % 3 == 0
    double t_end = 86400.0;     // [s]
    double cfl = 0.25;          // dt = cfl * h^2 / alpha_max (<= 0.5)

    // Layer 1: x in [0, L/3] (left); layer 2: x in [L/3, L] (right).
    double k1 = 1.4, rho1 = 1600.0, cp1 = 900.0;
    double k2 = 0.9, rho2 = 1800.0, cp2 = 1000.0;

    BCKind bc_left = BCKind::Flux;
    BCKind bc_right = BCKind::Dirichlet;
    double tb_left = 0.0;       // Dirichlet temperature [K]
    double tb_right = 0.0;

    // fv2: conservative 2nd-order cell-centered FV (layer interface with
    // harmonic-mean conductivity); used for the two-layer pulse case.
    // fd4: 4th-order centered Laplacian with 6th-order ghost closures;
    // restricted to the homogeneous Dirichlet convergence case.
    Scheme scheme = Scheme::FV2;

    InitKind init = InitKind::Zero;
    double init_amp = 1.0;      // [K]
    long long init_mode = 8;    // sin(init_mode * pi * x / L)

    // Rectangular pulse at the left face, active on [pulse_t_on, pulse_t_off).
    double pulse_q = 0.0;       // [W/m^2], positive into the domain
    double pulse_t_on = 0.0;
    double pulse_t_off = 0.0;

    long long frame_every = 96;  // write a temperature frame every N steps
    long long snap_every = 288;  // write a recovery snapshot every N steps
    long long stop_after_steps = -1;  // >0: planned stop with EXIT_STOP

    bool analytic_sine_decay = false;  // emit convergence metrics vs exact
    // "none" | "sine_decay"

    std::string raw;        // exact deck bytes
    uint64_t hash = 0;      // FNV-1a of raw; stored in every snapshot
};

// Load and fully validate a deck. Any problem calls die(EXIT_BAD_INPUT, ...).
Deck load_deck(const std::filesystem::path& file);

}  // namespace ht
