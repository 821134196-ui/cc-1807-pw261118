#include "io.hpp"

#include "common.hpp"

#include <algorithm>
#include <cinttypes>
#include <cstring>
#include <io.h>

namespace ht {
namespace {

void put_u32(char* p, std::uint32_t v) { std::memcpy(p, &v, 4); }
void put_u64(char* p, std::uint64_t v) { std::memcpy(p, &v, 8); }
void put_i64(char* p, std::int64_t v) { std::memcpy(p, &v, 8); }
void put_f64(char* p, double v) { std::memcpy(p, &v, 8); }

std::uint32_t get_u32(const char* p) {
    std::uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
std::uint64_t get_u64(const char* p) {
    std::uint64_t v;
    std::memcpy(&v, p, 8);
    return v;
}
std::int64_t get_i64(const char* p) {
    std::int64_t v;
    std::memcpy(&v, p, 8);
    return v;
}
double get_f64(const char* p) {
    double v;
    std::memcpy(&v, p, 8);
    return v;
}

bool read_all(const std::filesystem::path& p, std::string& bytes,
              std::string& err) {
    FILE* f = std::fopen(p.string().c_str(), "rb");
    if (!f) {
        err = "cannot open " + p.string();
        return false;
    }
    if (std::fseek(f, 0, SEEK_END) != 0) {
        std::fclose(f);
        err = "seek failed: " + p.string();
        return false;
    }
    long sz = std::ftell(f);
    if (sz < 0) {
        std::fclose(f);
        err = "ftell failed: " + p.string();
        return false;
    }
    std::fseek(f, 0, SEEK_SET);
    bytes.resize(static_cast<std::size_t>(sz));
    if (sz > 0 &&
        std::fread(bytes.data(), 1, static_cast<std::size_t>(sz), f) !=
            static_cast<std::size_t>(sz)) {
        std::fclose(f);
        err = "short read: " + p.string();
        return false;
    }
    std::fclose(f);
    return true;
}

std::string frame_name(long long step) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "f_%06lld.frame", step);
    return buf;
}

std::string snap_name(long long step) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "s_%06lld.snap", step);
    return buf;
}

}  // namespace

// ---------------------------------------------------------------------------
// Temperature frames
// ---------------------------------------------------------------------------

void write_frame(const std::filesystem::path& frames_dir,
                 long long step, double t, const std::vector<double>& T) {
    const auto N = static_cast<std::uint64_t>(T.size());
    const std::uint64_t payload = N * sizeof(double);

    char hdr[FRAME_HEADER_LEN];
    std::memset(hdr, 0, sizeof(hdr));
    std::memcpy(hdr, FRAME_MAGIC, 8);
    put_u32(hdr + 8, FRAME_HEADER_LEN);
    put_u32(hdr + 12, 1u);
    put_u64(hdr + 16, N);
    put_i64(hdr + 24, step);
    put_f64(hdr + 32, t);
    put_u64(hdr + 40, payload);

    std::string blob;
    blob.resize(FRAME_HEADER_LEN + payload);
    std::memcpy(blob.data(), hdr, FRAME_HEADER_LEN);
    std::memcpy(blob.data() + FRAME_HEADER_LEN, T.data(), payload);

    std::uint32_t crc = crc32(blob.data(), FRAME_HEADER_LEN - 16);  // [0,48)
    crc = crc32_update(crc, blob.data() + FRAME_HEADER_LEN, payload);
    put_u32(blob.data() + 48, crc);

    atomic_write_file(frames_dir / frame_name(step), blob.data(), blob.size());
}

bool read_frame(const std::filesystem::path& p, std::vector<double>& T,
                long long& step, double& t, std::string& err) {
    std::string bytes;
    if (!read_all(p, bytes, err)) return false;

    if (bytes.size() < FRAME_HEADER_LEN) {
        err = "frame truncated (no complete header): " + p.string();
        return false;
    }
    if (std::memcmp(bytes.data(), FRAME_MAGIC, 8) != 0) {
        err = "bad frame magic: " + p.string();
        return false;
    }
    if (get_u32(bytes.data() + 8) != FRAME_HEADER_LEN ||
        get_u32(bytes.data() + 12) != 1u) {
        err = "unsupported frame header/version: " + p.string();
        return false;
    }
    const std::uint64_t N = get_u64(bytes.data() + 16);
    const std::uint64_t payload = get_u64(bytes.data() + 40);
    if (payload != N * sizeof(double)) {
        err = "frame payload size inconsistent with N: " + p.string();
        return false;
    }
    if (bytes.size() != FRAME_HEADER_LEN + payload) {
        err = "frame truncated or appended (size mismatch): " + p.string();
        return false;
    }
    std::uint32_t expect = crc32(bytes.data(), FRAME_HEADER_LEN - 16);
    expect = crc32_update(expect,
                          bytes.data() + FRAME_HEADER_LEN, payload);
    if (get_u32(bytes.data() + 48) != expect) {
        err = "frame CRC mismatch (tampered or half-written): " + p.string();
        return false;
    }

    step = static_cast<long long>(get_i64(bytes.data() + 24));
    t = get_f64(bytes.data() + 32);
    T.resize(static_cast<std::size_t>(N));
    std::memcpy(T.data(), bytes.data() + FRAME_HEADER_LEN, payload);
    return true;
}

ScanResult scan_frames(const std::filesystem::path& frames_dir) {
    ScanResult res;
    std::error_code ec;
    if (!std::filesystem::exists(frames_dir, ec)) return res;

    for (const auto& e : std::filesystem::directory_iterator(frames_dir, ec)) {
        if (!e.is_regular_file()) continue;
        const std::string name = e.path().filename().string();
        if (name.size() < 7 || name.compare(0, 2, "f_") != 0 ||
            e.path().extension() != ".frame")
            continue;
        std::vector<double> T;
        long long step;
        double t;
        std::string err;
        if (read_frame(e.path(), T, step, t, err)) {
            res.frames.push_back(
                FrameInfo{step, t, static_cast<long long>(T.size()), e.path()});
        } else {
            ++res.invalid;
        }
    }
    std::sort(res.frames.begin(), res.frames.end(),
              [](const FrameInfo& a, const FrameInfo& b) {
                  return a.step < b.step;
              });
    return res;
}

// ---------------------------------------------------------------------------
// Recovery snapshots
// ---------------------------------------------------------------------------

void write_snapshot(const std::filesystem::path& rec_dir, const Solver& S) {
    const auto N = static_cast<std::uint64_t>(S.N);
    const std::uint64_t payload = N * sizeof(double);

    char hdr[SNAP_HEADER_LEN];
    std::memset(hdr, 0, sizeof(hdr));
    std::memcpy(hdr, SNAP_MAGIC, 8);
    put_u32(hdr + 8, SNAP_HEADER_LEN);
    put_u32(hdr + 12, 1u);
    put_u64(hdr + 16, N);
    put_i64(hdr + 24, S.step);
    put_f64(hdr + 32, S.t);
    put_f64(hdr + 40, S.dt);
    put_f64(hdr + 48, S.q_in);
    put_f64(hdr + 56, S.q_out);
    put_f64(hdr + 64, S.E0);
    put_u64(hdr + 72, S.d.hash);
    put_u64(hdr + 80, payload);

    std::string blob;
    blob.resize(SNAP_HEADER_LEN + payload);
    std::memcpy(blob.data(), hdr, SNAP_HEADER_LEN);
    std::memcpy(blob.data() + SNAP_HEADER_LEN, S.T.data(), payload);

    std::uint32_t crc = crc32(blob.data(), 88);  // header bytes [0,88)
    crc = crc32_update(crc, blob.data() + SNAP_HEADER_LEN, payload);
    put_u32(blob.data() + 88, crc);

    const std::string name = snap_name(S.step);
    atomic_write_file(rec_dir / name, blob.data(), blob.size());

    // LATEST is itself replaced atomically; older confirmed snapshots remain.
    atomic_write_file(rec_dir / "LATEST", name.data(), name.size());
}

bool read_snapshot(const std::filesystem::path& p, Snapshot& s,
                   std::string& err) {
    std::string bytes;
    if (!read_all(p, bytes, err)) return false;

    if (bytes.size() < SNAP_HEADER_LEN) {
        err = "snapshot truncated (no complete header): " + p.string();
        return false;
    }
    if (std::memcmp(bytes.data(), SNAP_MAGIC, 8) != 0) {
        err = "bad snapshot magic: " + p.string();
        return false;
    }
    if (get_u32(bytes.data() + 8) != SNAP_HEADER_LEN ||
        get_u32(bytes.data() + 12) != 1u) {
        err = "unsupported snapshot header/version: " + p.string();
        return false;
    }
    const std::uint64_t N = get_u64(bytes.data() + 16);
    const std::uint64_t payload = get_u64(bytes.data() + 80);
    if (payload != N * sizeof(double)) {
        err = "snapshot payload size inconsistent with N: " + p.string();
        return false;
    }
    if (bytes.size() != SNAP_HEADER_LEN + payload) {
        err = "snapshot truncated or appended (size mismatch): " + p.string();
        return false;
    }
    std::uint32_t expect = crc32(bytes.data(), 88);
    expect = crc32_update(expect,
                          bytes.data() + SNAP_HEADER_LEN, payload);
    if (get_u32(bytes.data() + 88) != expect) {
        err = "snapshot CRC mismatch (tampered or half-written): " + p.string();
        return false;
    }

    s.N = static_cast<long long>(N);
    s.step = static_cast<long long>(get_i64(bytes.data() + 24));
    s.t = get_f64(bytes.data() + 32);
    s.dt = get_f64(bytes.data() + 40);
    s.q_in = get_f64(bytes.data() + 48);
    s.q_out = get_f64(bytes.data() + 56);
    s.E0 = get_f64(bytes.data() + 64);
    s.deck_hash = get_u64(bytes.data() + 72);
    s.T.resize(static_cast<std::size_t>(N));
    std::memcpy(s.T.data(), bytes.data() + SNAP_HEADER_LEN, payload);

    if (s.step < 0 || s.t < 0.0 || s.dt <= 0.0 || N < 24) {
        err = "snapshot contains implausible fields: " + p.string();
        return false;
    }
    return true;
}

void inspect_file(const std::filesystem::path& p) {
    std::string bytes;
    std::string err;
    if (!read_all(p, bytes, err))
        die(EXIT_BAD_SNAPSHOT, err);
    if (bytes.size() >= 8 &&
        std::memcmp(bytes.data(), FRAME_MAGIC, 8) == 0) {
        std::vector<double> T;
        long long step;
        double t;
        if (!read_frame(p, T, step, t, err))
            die(EXIT_BAD_SNAPSHOT, err);
        std::printf("VALID frame: step=%lld t=%.17g N=%lld file=%s\n",
                    step, t, static_cast<long long>(T.size()),
                    p.string().c_str());
        return;
    }
    if (bytes.size() >= 8 &&
        std::memcmp(bytes.data(), SNAP_MAGIC, 8) == 0) {
        Snapshot s;
        if (!read_snapshot(p, s, err))
            die(EXIT_BAD_SNAPSHOT, err);
        std::printf(
            "VALID snapshot: step=%lld t=%.17g dt=%.17g q_in=%.17g "
            "q_out=%.17g E0=%.17g N=%lld file=%s\n",
            s.step, s.t, s.dt, s.q_in, s.q_out, s.E0, s.N,
            p.string().c_str());
        return;
    }
    die(EXIT_BAD_SNAPSHOT,
        "not a frame or snapshot (unknown magic): " + p.string());
}

// ---------------------------------------------------------------------------
// Heat report
// ---------------------------------------------------------------------------

void HeatReport::open(const std::filesystem::path& f, bool append) {
    file = f;
    if (append && std::filesystem::exists(f)) {
        FILE* old = std::fopen(f.string().c_str(), "rb");
        if (!old)
            die(EXIT_IO, "cannot read existing heat report: " + f.string());
        char line[1024];
        bool header_seen = false;
        while (std::fgets(line, sizeof(line), old)) {
            if (!header_seen) { header_seen = true; continue; }
            long long s;
            if (std::sscanf(line, "%lld,", &s) == 1)
                last_step = std::max(last_step, s);
        }
        std::fclose(old);
        fp = std::fopen(f.string().c_str(), "ab");
        if (!fp)
            die(EXIT_IO, "cannot append heat report: " + f.string());
        if (!header_seen)
            std::fputs("step,time,q_in,q_out,energy,balance\n", fp);
    } else {
        fp = std::fopen(f.string().c_str(), "wb");
        if (!fp)
            die(EXIT_IO, "cannot create heat report: " + f.string());
        std::fputs("step,time,q_in,q_out,energy,balance\n", fp);
    }
}

void HeatReport::write_row(long long step, double t, double qin, double qout,
                           double energy, double balance) {
    if (!fp) return;
    if (step <= last_step) return;  // never re-record an accepted step
    std::fprintf(fp, "%lld,%.17g,%.17g,%.17g,%.17g,%.6e\n", step, t, qin,
                 qout, energy, balance);
    std::fflush(fp);
    _commit(_fileno(fp));
    last_step = step;
}

void HeatReport::close() {
    if (fp) {
        std::fclose(fp);
        fp = nullptr;
    }
}

HeatReport::~HeatReport() { close(); }

}  // namespace ht
