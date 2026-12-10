#pragma once

#include "solver.hpp"

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace ht {

// ---- Temperature frames ---------------------------------------------------
// Binary layout (little-endian, 64-byte header):
//   char   magic[8] = "HTFRM001"
//   uint32 header_len = 64
//   uint32 version    = 1
//   uint64 N
//   int64  step
//   double t
//   uint64 payload_bytes = N*sizeof(double)
//   uint32 crc32  (over header bytes [0,48) and the payload)
//   uint32 reserved = 0
// followed by N little-endian doubles (cell temperatures).
inline constexpr const char* FRAME_MAGIC = "HTFRM001";
inline constexpr std::uint32_t FRAME_HEADER_LEN = 64;

struct FrameInfo {
    long long step = 0;
    double t = 0.0;
    long long N = 0;
    std::filesystem::path path;
};

struct ScanResult {
    std::vector<FrameInfo> frames;  // valid frames, sorted by step
    long long invalid = 0;          // torn / tampered / unreadable *.frame
};

void write_frame(const std::filesystem::path& frames_dir,
                 long long step, double t, const std::vector<double>& T);

// Strict validation of one frame file; returns false + reason on any problem
// (truncated half-frame, bad magic, size mismatch, CRC mismatch).
bool read_frame(const std::filesystem::path& p, std::vector<double>& T,
                long long& step, double& t, std::string& err);

// Scan every f_*.frame in a directory; invalid files are counted, never fatal.
ScanResult scan_frames(const std::filesystem::path& frames_dir);

// ---- Recovery snapshots ---------------------------------------------------
// Binary layout (little-endian, 96-byte header):
//   char   magic[8] = "HTSNP001"
//   uint32 header_len = 96
//   uint32 version    = 1
//   uint64 N
//   int64  step
//   double t, dt, q_in, q_out, E0
//   uint64 deck_hash
//   uint64 payload_bytes
//   uint32 crc32  (over header bytes [0,88) and the payload)
//   uint32 reserved = 0
// followed by N doubles of the accepted complete state.
inline constexpr const char* SNAP_MAGIC = "HTSNP001";
inline constexpr std::uint32_t SNAP_HEADER_LEN = 96;

struct Snapshot {
    long long N = 0;
    long long step = 0;
    double t = 0.0;
    double dt = 0.0;
    double q_in = 0.0;
    double q_out = 0.0;
    double E0 = 0.0;
    std::uint64_t deck_hash = 0;
    std::vector<double> T;
};

void write_snapshot(const std::filesystem::path& rec_dir, const Solver& S);

// Non-fatal strict read; caller decides whether to die with EXIT_BAD_SNAPSHOT.
bool read_snapshot(const std::filesystem::path& p, Snapshot& s,
                   std::string& err);

// Print human-readable validation of a frame or snapshot; exits 0/3.
void inspect_file(const std::filesystem::path& p);

// ---- Heat report (CSV, one row per emitted frame) ------------------------
// Header: step,time,q_in,q_out,energy,balance
// Append-only with idempotent step guard: a lagging report simply has fewer
// rows; resume never re-records a step already present.
struct HeatReport {
    std::filesystem::path file;
    FILE* fp = nullptr;
    long long last_step = -1;

    void open(const std::filesystem::path& f, bool append);
    // append=true  (resume): scan existing rows to find last_step and append;
    // append=false (fresh run): recreate the report with its header.
    void write_row(long long step, double t, double q_in, double q_out,
                   double energy, double balance);
    void close();
    ~HeatReport();
};

}  // namespace ht
