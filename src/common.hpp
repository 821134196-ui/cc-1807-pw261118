#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace ht {

// Process exit codes (documented in README.md).
inline constexpr int EXIT_OK = 0;
inline constexpr int EXIT_BAD_INPUT = 2;     // malformed / truncated input deck
inline constexpr int EXIT_BAD_SNAPSHOT = 3;  // corrupt, truncated or mismatched snapshot
inline constexpr int EXIT_IO = 4;            // file system failure
inline constexpr int EXIT_STOP = 10;         // planned stop (simulated interruption)

[[noreturn]] void die(int code, const std::string& msg);

// CRC32 (IEEE 802.3, reflected polynomial 0xEDB88320).
uint32_t crc32_update(uint32_t crc, const void* data, std::size_t len);
uint32_t crc32(const void* data, std::size_t len);

// FNV-1a 64-bit hash (used to bind a snapshot to its input deck).
uint64_t fnv1a64(const void* data, std::size_t len);

// Durable atomic replace: write "<dst>.tmp", fsync, then rename over dst.
void atomic_write_file(const std::filesystem::path& dst,
                       const void* data, std::size_t len);

// Read a whole small file; exits with `missing_code` when it cannot be opened
// and with EXIT_BAD_INPUT when it exceeds max_bytes.
std::string read_file(const std::filesystem::path& p,
                      std::size_t max_bytes, int missing_code);

// Peak working set size of the current process in bytes (0 if unavailable).
uint64_t peak_rss_bytes();

}  // namespace ht
