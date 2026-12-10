#include "solver.hpp"

#include "common.hpp"

#include <algorithm>
#include <cmath>

namespace ht {

namespace {
constexpr double PI = 3.141592653589793238462643383279502884;
}

Solver::Solver(const Deck& deck) : d(deck) {
    N = d.N;
    L = d.L;
    h = L / static_cast<double>(N);

    const long long n1 = N / 3;  // layer-1 cell count; interface at face n1
    const double alpha1 = d.k1 / (d.rho1 * d.cp1);
    const double alpha2 = d.k2 / (d.rho2 * d.cp2);
    alpha_max = std::max(alpha1, alpha2);

    const double dt0 = d.cfl * h * h / alpha_max;
    double raw = d.t_end / dt0;
    long long nsteps = std::llround(raw);
    if (std::fabs(raw - static_cast<double>(nsteps)) > 1e-6)
        nsteps = static_cast<long long>(std::ceil(raw));
    if (nsteps < 1)
        die(EXIT_BAD_INPUT, "t_end smaller than one stable step");
    total_steps = nsteps;
    dt = d.t_end / static_cast<double>(total_steps);

    s_on = std::llround(d.pulse_t_on / dt);
    s_off = std::llround(d.pulse_t_off / dt);
    if (d.stop_after_steps > total_steps)
        die(EXIT_BAD_INPUT,
            "stop_after_steps exceeds the total number of steps");

    T.resize(N);
    acc.resize(N);
    tmp.resize(N);
    rhs.resize(N);
    F.resize(N + 1);
    G.resize(N + 4);
    kf.resize(N + 1);
    rcv.resize(N);

    const double k_harm = 2.0 * d.k1 * d.k2 / (d.k1 + d.k2);
    for (long long j = 0; j <= N; ++j) {
        if (j == 0)
            kf[j] = d.k1;
        else if (j == N)
            kf[j] = (N - 1 < n1) ? d.k1 : d.k2;
        else if (j == n1)
            kf[j] = k_harm;  // interface face, harmonic mean (flux continuous)
        else
            kf[j] = (j < n1) ? d.k1 : d.k2;
    }
    for (long long i = 0; i < N; ++i) {
        const double rho = (i < n1) ? d.rho1 : d.rho2;
        const double cp = (i < n1) ? d.cp1 : d.cp2;
        rcv[i] = rho * cp * h;
    }
}

void Solver::init_state() {
    step = 0;
    t = 0.0;
    q_in = 0.0;
    q_out = 0.0;
    q_in_comp = 0.0;
    q_out_comp = 0.0;
    if (d.init == InitKind::Sine) {
        const double m = static_cast<double>(d.init_mode);
        for (long long i = 0; i < N; ++i) {
            const double x = (static_cast<double>(i) + 0.5) * h;
            T[i] = d.init_amp * std::sin(m * PI * x / L);
        }
    } else {
        std::fill(T.begin(), T.end(), 0.0);
    }
    E0 = internal_energy();
}

bool Solver::pulse_active(double sfrac) const {
    return sfrac >= static_cast<double>(s_on) - 1e-9 &&
           sfrac < static_cast<double>(s_off) - 1e-9;
}

double Solver::pulse_stage_flux(long long n, double frac) const {
    if (d.bc_left != BCKind::Flux || d.pulse_q == 0.0) return 0.0;
    const double on = static_cast<double>(s_on);
    const double off = static_cast<double>(s_off);
    const double lo = std::max(static_cast<double>(n), on);
    const double hi = std::min(static_cast<double>(n + 1), off);
    const double overlap = hi - lo;  // covered length in step units
    if (overlap >= 1.0 - 1e-12) return d.pulse_q;  // whole step inside pulse
    if (overlap <= 1e-12) return 0.0;               // whole step outside
    const double sfrac = static_cast<double>(n) + frac;
    return pulse_active(sfrac) ? d.pulse_q : 0.0;
}

void Solver::add_q_in(double v) {
    const double y = v - q_in_comp;
    const double sum = q_in + y;
    q_in_comp = (sum - q_in) - y;
    q_in = sum;
}

void Solver::add_q_out(double v) {
    const double y = v - q_out_comp;
    const double sum = q_out + y;
    q_out_comp = (sum - q_out) - y;
    q_out = sum;
}

void Solver::rhs_eval(const std::vector<double>& Tv, long long n, double frac,
                      std::vector<double>& out, double& qin, double& qout) {
    qin = 0.0;
    qout = 0.0;

    if (d.scheme == Scheme::FD4) {
        // ---- 4th-order centered Laplacian + 6th-order ghost closure ------
        // Ghost at x=-h/2 (Tm1) from Tb and T0..T4 (degree-5 interpolation):
        //   Tb = (63*Tm1 + 315*T0 - 210*T1 + 126*T2 - 45*T3 + 7*T4)/256
        const double Tm1 =
            (256.0 * d.tb_left - 315.0 * Tv[0] + 210.0 * Tv[1] -
             126.0 * Tv[2] + 45.0 * Tv[3] - 7.0 * Tv[4]) / 63.0;
        // Ghost at x=-3h/2 (Tm2), degree-5 extrapolation:
        //   Tm2 = (105*Tm1 - 256*Tb + 210*T0 - 70*T1 + 21*T2 - 3*T3)/7
        const double Tm2 =
            (105.0 * Tm1 - 256.0 * d.tb_left + 210.0 * Tv[0] -
             70.0 * Tv[1] + 21.0 * Tv[2] - 3.0 * Tv[3]) / 7.0;
        // Right mirror.
        const double TN =
            (256.0 * d.tb_right - 315.0 * Tv[N - 1] +
             210.0 * Tv[N - 2] - 126.0 * Tv[N - 3] +
             45.0 * Tv[N - 4] - 7.0 * Tv[N - 5]) / 63.0;
        const double TNp1 =
            (105.0 * TN - 256.0 * d.tb_right + 210.0 * Tv[N - 1] -
             70.0 * Tv[N - 2] + 21.0 * Tv[N - 3] -
             3.0 * Tv[N - 4]) / 7.0;

        G[0] = Tm2;
        G[1] = Tm1;
        for (long long i = 0; i < N; ++i) G[2 + i] = Tv[i];
        G[N + 2] = TN;
        G[N + 3] = TNp1;

        const double alpha = d.k1 / (d.rho1 * d.cp1);  // homogeneous case
        for (long long i = 0; i < N; ++i) {
            const double lap =
                (-G[i] + 16.0 * G[i + 1] - 30.0 * G[i + 2] +
                 16.0 * G[i + 3] - G[i + 4]) /
                (12.0 * h * h);
            out[i] = alpha * lap;
        }

        // Boundary conductive fluxes for the energy report (4th-order
        // one-sided gradients; the fd4 operator itself is not in strict
        // telescoping form, so the ledger is diagnostic only).
        const double g0 = (-352.0 / 105.0 * d.tb_left +
                           35.0 / 8.0 * Tv[0] - 35.0 / 24.0 * Tv[1] +
                           21.0 / 40.0 * Tv[2] - 5.0 / 56.0 * Tv[3]) / h;
        const double gN = (352.0 / 105.0 * d.tb_right -
                           35.0 / 8.0 * Tv[N - 1] +
                           35.0 / 24.0 * Tv[N - 2] -
                           21.0 / 40.0 * Tv[N - 3] +
                           5.0 / 56.0 * Tv[N - 4]) / h;
        qout = d.k1 * g0 + (-d.k1 * gN);
        return;
    }

    // ---- fv2: conservative 2nd-order finite volumes ----------------------
    // Left boundary face (j = 0).
    if (d.bc_left == BCKind::Flux) {
        const double q = pulse_stage_flux(n, frac);
        F[0] = -q;  // physical inflow q  <=>  k dT/dx = -q
        qin = q;
    } else {
        // 4th-order one-sided gradient at the Dirichlet face.
        const double g0 = (-352.0 / 105.0 * d.tb_left +
                           35.0 / 8.0 * Tv[0] - 35.0 / 24.0 * Tv[1] +
                           21.0 / 40.0 * Tv[2] - 5.0 / 56.0 * Tv[3]) / h;
        F[0] = kf[0] * g0;
        qout += F[0];  // outflow across the left end
    }

    // Interior faces (j = 1 .. N-1): 2nd-order central gradient.
    // At j == N/3 the face is the material interface and kf[j] is the
    // harmonic mean, which enforces flux continuity across the layer jump.
    for (long long j = 1; j < N; ++j) {
        const double g = (Tv[j] - Tv[j - 1]) / h;
        F[j] = kf[j] * g;
    }

    // Right boundary face (j = N).
    if (d.bc_right == BCKind::Flux) {
        F[N] = 0.0;  // insulated right end
    } else {
        const double gN = (352.0 / 105.0 * d.tb_right -
                           35.0 / 8.0 * Tv[N - 1] +
                           35.0 / 24.0 * Tv[N - 2] -
                           21.0 / 40.0 * Tv[N - 3] +
                           5.0 / 56.0 * Tv[N - 4]) / h;
        F[N] = kf[N] * gN;
        qout += -F[N];  // outflow across the right end
    }

    for (long long i = 0; i < N; ++i)
        out[i] = (F[i + 1] - F[i]) / rcv[i];
}

void Solver::advance() {
    static constexpr double w[4] = {1.0 / 6.0, 1.0 / 3.0, 1.0 / 3.0, 1.0 / 6.0};
    static constexpr double frac[4] = {0.0, 0.5, 0.5, 1.0};

    double qin_s = 0.0;
    double qout_s = 0.0;
    const long long old_step = step;

    // Stage 1: k1 = rhs(T, t)
    rhs_eval(T, step, frac[0], rhs, qin_s, qout_s);
    add_q_out(dt * w[0] * qout_s);
    for (long long i = 0; i < N; ++i) {
        acc[i] = T[i] + dt * w[0] * rhs[i];
        tmp[i] = T[i] + 0.5 * dt * rhs[i];
    }

    // Stage 2: k2 = rhs(T + dt/2 k1, t + dt/2)
    rhs_eval(tmp, step, frac[1], rhs, qin_s, qout_s);
    add_q_out(dt * w[1] * qout_s);
    for (long long i = 0; i < N; ++i) {
        acc[i] += dt * w[1] * rhs[i];
        tmp[i] = T[i] + 0.5 * dt * rhs[i];
    }

    // Stage 3: k3 = rhs(T + dt/2 k2, t + dt/2)
    rhs_eval(tmp, step, frac[2], rhs, qin_s, qout_s);
    add_q_out(dt * w[2] * qout_s);
    for (long long i = 0; i < N; ++i) {
        acc[i] += dt * w[2] * rhs[i];
        tmp[i] = T[i] + dt * rhs[i];
    }

    // Stage 4: k4 = rhs(T + dt k3, t + dt)
    rhs_eval(tmp, step, frac[3], rhs, qin_s, qout_s);
    add_q_out(dt * w[3] * qout_s);
    for (long long i = 0; i < N; ++i)
        acc[i] += dt * w[3] * rhs[i];

    T.swap(acc);
    ++step;
    t = dt * static_cast<double>(step);

    // Prescribed pulse energy is accounted from the step schedule itself
    // (exact overlap of the completed interval with [s_on, s_off)); this is
    // independent of RK stage sampling at the rectangular edge and of output
    // cadence, so the cumulative input heat is a stable ledger quantity.
    if (d.bc_left == BCKind::Flux && d.pulse_q != 0.0) {
        const long long lo = std::max(old_step, s_on);
        const long long hi = std::min(step, s_off);
        if (hi > lo)
            add_q_in(d.pulse_q * dt * static_cast<double>(hi - lo));
    }
}

double Solver::internal_energy() const {
    double e = 0.0;
    for (long long i = 0; i < N; ++i)
        e += rcv[i] * T[i];
    return e;
}

double Solver::balance_residual() const {
    return q_in - q_out - (internal_energy() - E0);
}

double Solver::exact_sine(double x, double time) const {
    const double alpha = d.k1 / (d.rho1 * d.cp1);
    const double m = static_cast<double>(d.init_mode);
    const double k = m * PI / L;
    return d.init_amp * std::sin(k * x) * std::exp(-alpha * k * k * time);
}

}  // namespace ht
