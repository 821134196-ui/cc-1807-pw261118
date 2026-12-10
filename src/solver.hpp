#pragma once

#include "deck.hpp"

#include <vector>

namespace ht {

// Conservative cell-centered finite-volume solver for
//   rho(x) cp(x) dT/dt = d/dx ( k(x) dT/dx ) + source
// on a uniform grid of N cells of width h = L/N, with the layer interface
// exactly at face N/3 (x = L/3).
//
// Two spatial discretisations are selected per run by the deck key 'scheme':
//
//  * fv2 (two-layer pulse case): conservative cell-centered finite volumes
//    on a uniform grid. Every interior face (including the material interface
//    at face N/3 = L/3) uses a 2nd-order central gradient with the
//    harmonic-mean conductivity at the interface, so the discrete update
//    telescopes exactly and energy conservation holds to roundoff.
//
//  * fd4 (homogeneous convergence case): the standard 4th-order five-point
//    centered Laplacian on cell centers, closed at the Dirichlet ends by
//    6th-order-accurate ghost-cell reconstruction from the boundary datum.
//
// Time integration is classical RK4 with a CFL-limited step so temporal
// error is far below the spatial order target.
//
// Heat accounting is integral-based and independent of output cadence:
//   q_in  = cumulative prescribed pulse energy entering at the left face
//           [J/m^2], summed from the step/pulse-window overlap with Kahan
//           compensation (the stage pulse flux is made consistent with it);
//   q_out = cumulative net conductive outflow through the Dirichlet ends,
//           accumulated with the RK4 stage weights;
//   E     = sum_i rho_i cp_i h T_i  (sensible energy per unit area).
// The discrete identity  E - E0 = q_in - q_out  holds to roundoff.
struct Solver {
    explicit Solver(const Deck& deck);

    const Deck& d;
    long long N = 0;
    double L = 0.0;
    double h = 0.0;
    double alpha_max = 0.0;

    double dt = 0.0;
    long long total_steps = 0;
    long long s_on = 0;    // pulse window in integer step indices
    long long s_off = 0;

    long long step = 0;    // number of completed steps
    double t = 0.0;

    double q_in = 0.0;
    double q_out = 0.0;
    double E0 = 0.0;

  private:
    // Kahan compensation so cumulative heat keeps full roundoff accuracy
    // over tens of thousands of stages (matters for the <0.2% heat check).
    double q_in_comp = 0.0;
    double q_out_comp = 0.0;
    void add_q_in(double v);
    void add_q_out(double v);

  public:

    // Working arrays (all sized N except face conductivities, size N+1).
    std::vector<double> T;     // cell temperatures
    std::vector<double> acc;   // RK4 accumulator / new state
    std::vector<double> tmp;   // RK4 stage state
    std::vector<double> rhs;   // dT/dt
    std::vector<double> F;     // k * dT/dx at faces 0..N (fv2)
    std::vector<double> G;     // ghost-augmented state, size N+4 (fd4)
    std::vector<double> kf;    // face conductivity
    std::vector<double> rcv;   // rho*cp*h per cell (heat capacity / area)

    void init_state();

    // RHS at RK stage of step `n` with stage offset frac in {0, .5, 1}.
    // Returns the stage boundary energy fluxes [W/m^2]:
    //   qin  : prescribed source entering the left face (pulse only)
    //   qout : net conductive heat leaving through Dirichlet ends
    void rhs_eval(const std::vector<double>& Tv, long long n, double frac,
                  std::vector<double>& out, double& qin, double& qout);

    // Pulse flux seen by one RK stage. Pulse edges are aligned to step
    // boundaries in the delivered decks; for a fully covered step every stage
    // sees the constant pulse value (so RK4 integrates the rectangular forcing
    // exactly and the discrete energy ledger closes to roundoff). A step that
    // actually contains an edge falls back to point sampling at stage time.
    double pulse_stage_flux(long long n, double frac) const;

    // Advance one RK4 step; accumulate q_out from stage fluxes and add the
    // exact scheduled pulse energy for the completed step to q_in.
    void advance();

    bool pulse_active(double sfrac) const;
    double internal_energy() const;
    double balance_residual() const;  // q_in - q_out - (E - E0)

    // Exact solution of the homogeneous sine-decay verification case.
    double exact_sine(double x, double time) const;
};

}  // namespace ht
