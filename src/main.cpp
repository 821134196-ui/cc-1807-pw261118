#include "common.hpp"
#include "deck.hpp"
#include "io.hpp"
#include "solver.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;
using namespace ht;

namespace {

void usage() {
    std::fprintf(stderr,
                 "usage:\n"
                 "  heatsim run --deck <deck.in> --out <run-dir> "
                 "[--resume <snap.snap>] [--stop-after-steps K]\n"
                 "  heatsim memcheck --cells <N> [--steps K]\n"
                 "  heatsim inspect <frame|snapshot>\n");
}

struct RunArgs {
    std::string deck;
    std::string out;
    std::string resume;
    long long stop_after_steps = -1;
};

std::string get_opt(int argc, char** argv, int& i, const std::string& key) {
    if (i + 1 >= argc)
        die(EXIT_BAD_INPUT, "missing value for option " + key);
    return argv[++i];
}

void write_metrics(const Solver& S, const fs::path& out_dir) {
    double l2_sq = 0.0;
    double linf = 0.0;
    for (long long i = 0; i < S.N; ++i) {
        const double x = (static_cast<double>(i) + 0.5) * S.h;
        const double te = S.exact_sine(x, S.t);
        const double e = S.T[i] - te;
        l2_sq += e * e;
        linf = std::max(linf, std::fabs(e));
    }
    const double l2 = std::sqrt(S.h * l2_sq);
    FILE* f = std::fopen((out_dir / "metrics.json").string().c_str(), "wb");
    if (!f)
        die(EXIT_IO, "cannot write metrics.json in " + out_dir.string());
    std::fprintf(f,
                 "{\n"
                 "  \"N\": %lld,\n"
                 "  \"h\": %.17g,\n"
                 "  \"t_end\": %.17g,\n"
                 "  \"L2\": %.17g,\n"
                 "  \"Linf\": %.17g\n"
                 "}\n",
                 S.N, S.h, S.t, l2, linf);
    std::fclose(f);
    std::printf("analytic metrics: N=%lld h=%.6g L2=%.6e Linf=%.6e\n", S.N,
                S.h, l2, linf);
}

int cmd_run(int argc, char** argv) {
    RunArgs a;
    for (int i = 0; i < argc; ++i) {
        const std::string key = argv[i];
        if (key == "--deck")
            a.deck = get_opt(argc, argv, i, key);
        else if (key == "--out")
            a.out = get_opt(argc, argv, i, key);
        else if (key == "--resume")
            a.resume = get_opt(argc, argv, i, key);
        else if (key == "--stop-after-steps")
            a.stop_after_steps = std::atoll(get_opt(argc, argv, i, key).c_str());
        else
            die(EXIT_BAD_INPUT, "unknown option: " + key);
    }
    if (a.deck.empty() || a.out.empty()) {
        usage();
        die(EXIT_BAD_INPUT, "run requires --deck and --out");
    }
    if (a.stop_after_steps > 0)
        if (a.stop_after_steps < 1)
            die(EXIT_BAD_INPUT, "stop-after-steps must be >= 1");

    Deck deck = load_deck(a.deck);
    if (a.stop_after_steps > 0)
        deck.stop_after_steps = a.stop_after_steps;

    Solver S(deck);
    const fs::path out_dir(a.out);
    const fs::path frames_dir = out_dir / "frames";
    const fs::path rec_dir = out_dir / "recovery";
    std::error_code ec;
    fs::create_directories(frames_dir, ec);
    fs::create_directories(rec_dir, ec);

    HeatReport heat;
    heat.open(out_dir / "heat.csv", /*append=*/!a.resume.empty());

    if (!a.resume.empty()) {
        Snapshot snap;
        std::string err;
        if (!read_snapshot(a.resume, snap, err))
            die(EXIT_BAD_SNAPSHOT, "snapshot rejected -> " + err);
        if (snap.deck_hash != deck.hash)
            die(EXIT_BAD_SNAPSHOT,
                "snapshot rejected -> deck hash mismatch (different input "
                "deck than the accepted run)");
        if (snap.N != S.N)
            die(EXIT_BAD_SNAPSHOT,
                "snapshot rejected -> cell count N mismatch");
        if (std::fabs(snap.dt - S.dt) > 1e-9 * S.dt)
            die(EXIT_BAD_SNAPSHOT,
                "snapshot rejected -> time step dt mismatch");
        if (snap.step > S.total_steps)
            die(EXIT_BAD_SNAPSHOT,
                "snapshot rejected -> step beyond t_end");

        S.T = std::move(snap.T);
        S.step = snap.step;
        S.t = snap.t;
        S.q_in = snap.q_in;
        S.q_out = snap.q_out;
        S.E0 = snap.E0;

        const ScanResult scan = scan_frames(frames_dir);
        if (scan.invalid > 0)
            std::printf(
                "[resume] ignored %lld incomplete/tampered frame file(s); "
                "accepted frames: %lld\n",
                scan.invalid, static_cast<long long>(scan.frames.size()));
        std::printf(
            "[resume] accepted snapshot step=%lld t=%.6f q_in=%.6f "
            "q_out=%.6f from %s\n",
            S.step, S.t, S.q_in, S.q_out, a.resume.c_str());
    } else {
        S.init_state();
        write_frame(frames_dir, S.step, S.t, S.T);
        heat.write_row(S.step, S.t, S.q_in, S.q_out, S.internal_energy(),
                       S.balance_residual());
        std::printf("[run] fresh start: N=%lld dt=%.9g steps=%lld "
                    "pulse=[%lld,%lld)\n",
                    S.N, S.dt, S.total_steps, S.s_on, S.s_off);
    }

    while (S.step < S.total_steps) {
        S.advance();

        if (S.step % deck.frame_every == 0) {
            write_frame(frames_dir, S.step, S.t, S.T);
            heat.write_row(S.step, S.t, S.q_in, S.q_out,
                           S.internal_energy(), S.balance_residual());
        }
        if (S.step % deck.snap_every == 0)
            write_snapshot(rec_dir, S);

        if (deck.stop_after_steps > 0 && S.step == deck.stop_after_steps) {
            heat.close();
            std::printf(
                "[stop] planned stop at step %lld t=%.6f (simulated "
                "interruption); snapshot/frame/report up to this step are "
                "committed\n",
                S.step, S.t);
            return EXIT_STOP;
        }
    }

    // Normal end: guarantee a final frame, report row and recovery point.
    if (S.step % deck.frame_every != 0) {
        write_frame(frames_dir, S.step, S.t, S.T);
        heat.write_row(S.step, S.t, S.q_in, S.q_out, S.internal_energy(),
                       S.balance_residual());
    }
    if (S.step % deck.snap_every != 0)
        write_snapshot(rec_dir, S);

    heat.close();

    std::printf(
        "[done] steps=%lld t=%.6f q_in=%.9g q_out=%.9g E-E0=%.9g "
        "balance=%.3e\n",
        S.step, S.t, S.q_in, S.q_out,
        S.internal_energy() - S.E0, S.balance_residual());

    if (deck.analytic_sine_decay)
        write_metrics(S, out_dir);

    const std::uint64_t rss = peak_rss_bytes();
    std::printf("PEAK_RSS_BYTES=%llu PEAK_RSS_MIB=%.2f\n",
                static_cast<unsigned long long>(rss),
                static_cast<double>(rss) / 1048576.0);
    return EXIT_OK;
}

int cmd_memcheck(int argc, char** argv) {
    long long cells = 1'000'000;
    long long steps = 3;
    for (int i = 0; i < argc; ++i) {
        const std::string key = argv[i];
        if (key == "--cells")
            cells = std::atoll(get_opt(argc, argv, i, key).c_str());
        else if (key == "--steps")
            steps = std::atoll(get_opt(argc, argv, i, key).c_str());
        else
            die(EXIT_BAD_INPUT, "unknown option: " + key);
    }
    if (cells < 24 || steps < 1)
        die(EXIT_BAD_INPUT, "memcheck needs --cells >= 24 and --steps >= 1");

    // Homogeneous million-cell column built directly, bypassing deck parsing
    // (the deck-level N%3 rule only exists for the two-layer setup).
    Deck d;
    d.N = cells;
    d.L = 3.0;
    d.t_end = 3600.0;
    d.cfl = 0.25;
    d.k1 = d.k2 = 1.4;
    d.rho1 = d.rho2 = 1600.0;
    d.cp1 = d.cp2 = 900.0;
    d.bc_left = BCKind::Flux;
    d.bc_right = BCKind::Dirichlet;
    d.pulse_q = 45.0;
    d.pulse_t_off = 1800.0;

    Solver S(d);
    S.init_state();
    for (long long k = 0; k < steps; ++k)
        S.advance();

    const std::uint64_t rss = peak_rss_bytes();
    std::printf("memcheck: cells=%lld steps=%lld N_vectors=%zu doubles=%zu\n",
                cells, steps, size_t(7), size_t(cells));
    std::printf("PEAK_RSS_BYTES=%llu PEAK_RSS_MIB=%.2f\n",
                static_cast<unsigned long long>(rss),
                static_cast<double>(rss) / 1048576.0);
    return EXIT_OK;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        usage();
        return EXIT_BAD_INPUT;
    }
    const std::string cmd = argv[1];
    if (cmd == "run")
        return cmd_run(argc - 2, argv + 2);
    if (cmd == "memcheck")
        return cmd_memcheck(argc - 2, argv + 2);
    if (cmd == "inspect") {
        if (argc != 3) {
            usage();
            return EXIT_BAD_INPUT;
        }
        inspect_file(argv[2]);
        return EXIT_OK;
    }
    usage();
    return EXIT_BAD_INPUT;
}
