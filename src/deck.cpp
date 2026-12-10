#include "deck.hpp"

#include "common.hpp"

#include <charconv>
#include <map>
#include <string>

namespace ht {
namespace {

std::string trim(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' ||
                           s[a] == '\n'))
        ++a;
    std::size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' ||
                     s[b - 1] == '\r' || s[b - 1] == '\n'))
        --b;
    return s.substr(a, b - a);
}

bool parse_double(const std::string& s, double& v) {
    if (s.empty()) return false;
    auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}

bool parse_int64(const std::string& s, long long& v) {
    if (s.empty()) return false;
    auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}

[[noreturn]] void bad(const std::string& key, const std::string& why) {
    die(EXIT_BAD_INPUT, "invalid input deck key '" + key + "': " + why);
}

}  // namespace

Deck load_deck(const std::filesystem::path& file) {
    Deck d;
    d.raw = read_file(file, 1u << 20, EXIT_BAD_INPUT);
    d.hash = fnv1a64(d.raw.data(), d.raw.size());

    std::map<std::string, std::string> kv;
    {
        std::size_t pos = 0;
        int line_no = 0;
        while (pos <= d.raw.size()) {
            std::size_t nl = d.raw.find('\n', pos);
            std::string line = d.raw.substr(pos, nl == std::string::npos
                                                      ? std::string::npos
                                                      : nl - pos);
            pos = (nl == std::string::npos) ? d.raw.size() + 1 : nl + 1;
            ++line_no;

            std::size_t hash_pos = line.find('#');
            if (hash_pos != std::string::npos) line.erase(hash_pos);
            line = trim(line);
            if (line.empty()) continue;

            std::size_t eq = line.find('=');
            if (eq == std::string::npos)
                die(EXIT_BAD_INPUT,
                    "input deck line " + std::to_string(line_no) +
                        " is not 'key = value': " + line);
            std::string key = trim(line.substr(0, eq));
            std::string val = trim(line.substr(eq + 1));
            if (key.empty())
                die(EXIT_BAD_INPUT, "input deck line " +
                                        std::to_string(line_no) +
                                        " has an empty key");
            if (!kv.emplace(key, val).second)
                die(EXIT_BAD_INPUT, "duplicate key in input deck: " + key);
        }
    }

    auto need_d = [&](const char* key, double& out) {
        auto it = kv.find(key);
        if (it == kv.end()) die(EXIT_BAD_INPUT, "missing required key: " +
                                                    std::string(key));
        if (!parse_double(it->second, out)) bad(key, "not a finite number");
    };
    auto need_i = [&](const char* key, long long& out) {
        auto it = kv.find(key);
        if (it == kv.end()) die(EXIT_BAD_INPUT, "missing required key: " +
                                                    std::string(key));
        if (!parse_int64(it->second, out)) bad(key, "not an integer");
    };
    auto opt_d = [&](const char* key, double& out) {
        auto it = kv.find(key);
        if (it != kv.end()) {
            if (!parse_double(it->second, out)) bad(key, "not a number");
        }
    };
    auto opt_i = [&](const char* key, long long& out) {
        auto it = kv.find(key);
        if (it != kv.end()) {
            if (!parse_int64(it->second, out)) bad(key, "not an integer");
        }
    };
    auto need_s = [&](const char* key) -> std::string {
        auto it = kv.find(key);
        if (it == kv.end()) die(EXIT_BAD_INPUT, "missing required key: " +
                                                    std::string(key));
        return it->second;
    };

    need_d("L", d.L);
    need_i("N", d.N);
    need_d("t_end", d.t_end);
    opt_d("cfl", d.cfl);
    need_d("k1", d.k1);
    need_d("rho1", d.rho1);
    need_d("cp1", d.cp1);
    need_d("k2", d.k2);
    need_d("rho2", d.rho2);
    need_d("cp2", d.cp2);
    const std::string bl = need_s("bc_left");
    const std::string br = need_s("bc_right");
    const std::string ini = need_s("init");
    const std::string sch = [&] {
        auto it = kv.find("scheme");
        return it == kv.end() ? std::string("fv2") : it->second;
    }();
    opt_d("tb_left", d.tb_left);
    opt_d("tb_right", d.tb_right);
    opt_d("init_amp", d.init_amp);
    opt_i("init_mode", d.init_mode);
    opt_d("pulse_q", d.pulse_q);
    opt_d("pulse_t_on", d.pulse_t_on);
    opt_d("pulse_t_off", d.pulse_t_off);
    need_i("frame_every", d.frame_every);
    need_i("snap_every", d.snap_every);
    opt_i("stop_after_steps", d.stop_after_steps);
    const std::string ana = [&] {
        auto it = kv.find("analytic");
        return it == kv.end() ? std::string("none") : it->second;
    }();

    for (const auto& [key, val] : kv) {
        static const char* known[] = {
            "L", "N", "t_end", "cfl", "k1", "rho1", "cp1", "k2", "rho2",
            "cp2", "bc_left", "bc_right", "tb_left", "tb_right", "init",
            "init_amp", "init_mode", "pulse_q", "pulse_t_on", "pulse_t_off",
            "frame_every", "snap_every", "stop_after_steps", "analytic",
            "scheme"};
        bool known_key = false;
        for (const char* k : known)
            if (key == k) { known_key = true; break; }
        if (!known_key) die(EXIT_BAD_INPUT, "unknown key in input deck: " + key);
        (void)val;
    }

    if (!(d.L > 0.0) || !std::isfinite(d.L)) bad("L", "must be > 0");
    if (d.N < 24 || d.N % 3 != 0)
        bad("N", "must be an integer >= 24 divisible by 3 (interface at L/3)");
    if (!(d.t_end > 0.0) || !std::isfinite(d.t_end))
        bad("t_end", "must be > 0");
    if (!(d.cfl > 0.0) || d.cfl > 0.5)
        bad("cfl", "must satisfy 0 < cfl <= 0.5 for explicit RK4 diffusion");
    for (double v : {d.k1, d.rho1, d.cp1, d.k2, d.rho2, d.cp2})
        if (!(v > 0.0) || !std::isfinite(v))
            die(EXIT_BAD_INPUT, "material properties must all be > 0");
    if (!(d.init_amp == d.init_amp) || !std::isfinite(d.init_amp))
        bad("init_amp", "must be finite");
    if (d.init_mode < 1) bad("init_mode", "must be >= 1");
    if (!(d.pulse_q >= 0.0) || !std::isfinite(d.pulse_q))
        bad("pulse_q", "must be >= 0");
    if (!(d.pulse_t_on >= 0.0) || !(d.pulse_t_off >= d.pulse_t_on) ||
        d.pulse_t_off > d.t_end + 1e-9 * d.t_end)
        bad("pulse_t_on/pulse_t_off",
            "require 0 <= t_on <= t_off <= t_end");
    if (d.frame_every < 1) bad("frame_every", "must be >= 1");
    if (d.snap_every < 1) bad("snap_every", "must be >= 1");
    if (d.stop_after_steps >= 0) {
        // validated against total steps by the solver after dt is known;
        // here only sanity.
        if (d.stop_after_steps < 1)
            bad("stop_after_steps", "must be >= 1 when set");
    }

    if (bl == "flux") d.bc_left = BCKind::Flux;
    else if (bl == "dirichlet") d.bc_left = BCKind::Dirichlet;
    else bad("bc_left", "must be 'flux' or 'dirichlet'");
    if (br == "flux") d.bc_right = BCKind::Flux;
    else if (br == "dirichlet") d.bc_right = BCKind::Dirichlet;
    else bad("bc_right", "must be 'flux' or 'dirichlet' (flux = insulated)");
    if (ini == "zero") d.init = InitKind::Zero;
    else if (ini == "sine") d.init = InitKind::Sine;
    else bad("init", "must be 'zero' or 'sine'");
    if (sch == "fv2") d.scheme = Scheme::FV2;
    else if (sch == "fd4") {
        d.scheme = Scheme::FD4;
        if (d.k1 != d.k2 || d.rho1 != d.rho2 || d.cp1 != d.cp2)
            die(EXIT_BAD_INPUT,
                "scheme=fd4 is the homogeneous high-order convergence "
                "discretisation; layer properties must be identical");
        if (d.bc_left != BCKind::Dirichlet ||
            d.bc_right != BCKind::Dirichlet)
            die(EXIT_BAD_INPUT,
                "scheme=fd4 requires dirichlet boundaries on both ends");
    } else {
        bad("scheme", "must be 'fv2' or 'fd4'");
    }
    if (ana == "none") d.analytic_sine_decay = false;
    else if (ana == "sine_decay") {
        d.analytic_sine_decay = true;
        if (d.init != InitKind::Sine)
            die(EXIT_BAD_INPUT,
                "analytic=sine_decay requires init=sine");
        if (d.bc_left != BCKind::Dirichlet ||
            d.bc_right != BCKind::Dirichlet)
            die(EXIT_BAD_INPUT,
                "analytic=sine_decay requires both ends dirichlet");
        if (d.tb_left != 0.0 || d.tb_right != 0.0)
            die(EXIT_BAD_INPUT,
                "analytic=sine_decay requires tb_left=tb_right=0");
        if (d.k1 != d.k2 || d.rho1 != d.rho2 || d.cp1 != d.cp2)
            die(EXIT_BAD_INPUT,
                "analytic=sine_decay is the homogeneous convergence case; "
                "layer properties must be identical");
    } else {
        die(EXIT_BAD_INPUT, "analytic must be 'none' or 'sine_decay'");
    }

    return d;
}

}  // namespace ht
