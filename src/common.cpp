#include "common.hpp"

#include <cstdio>
#include <cstdlib>
#include <io.h>
#include <system_error>

#include <windows.h>
#include <psapi.h>

namespace ht {

[[noreturn]] void die(int code, const std::string& msg) {
    std::fprintf(stderr, "ERROR: %s\n", msg.c_str());
    std::fflush(stderr);
    std::exit(code);
}

uint32_t crc32_update(uint32_t crc, const void* data, std::size_t len) {
    static uint32_t table[256];
    static bool initialized = false;
    if (!initialized) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        initialized = true;
    }
    const auto* p = static_cast<const unsigned char*>(data);
    crc = ~crc;
    for (std::size_t i = 0; i < len; ++i)
        crc = table[(crc ^ p[i]) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

uint32_t crc32(const void* data, std::size_t len) {
    return crc32_update(0u, data, len);
}

uint64_t fnv1a64(const void* data, std::size_t len) {
    const auto* p = static_cast<const unsigned char*>(data);
    uint64_t h = 14695981039346656037ull;
    for (std::size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(p[i]);
        h *= 1099511628211ull;
    }
    return h;
}

void atomic_write_file(const std::filesystem::path& dst,
                       const void* data, std::size_t len) {
    std::filesystem::path tmp = dst;
    tmp += ".tmp";

    FILE* f = std::fopen(tmp.string().c_str(), "wb");
    if (!f)
        die(EXIT_IO, "cannot open for write: " + tmp.string());
    if (len != 0 && std::fwrite(data, 1, len, f) != len) {
        std::fclose(f);
        die(EXIT_IO, "write failed: " + tmp.string());
    }
    std::fflush(f);
    if (_commit(_fileno(f)) != 0) {
        std::fclose(f);
        die(EXIT_IO, "fsync failed: " + tmp.string());
    }
    if (std::fclose(f) != 0)
        die(EXIT_IO, "close failed: " + tmp.string());

    std::error_code ec;
    std::filesystem::rename(tmp, dst, ec);
    if (ec) {
        // MSVC usually replaces atomically; fall back explicitly if needed.
        std::filesystem::remove(dst, ec);
        ec.clear();
        std::filesystem::rename(tmp, dst, ec);
        if (ec)
            die(EXIT_IO, "atomic rename failed: " + dst.string());
    }
}

std::string read_file(const std::filesystem::path& p,
                      std::size_t max_bytes, int missing_code) {
    FILE* f = std::fopen(p.string().c_str(), "rb");
    if (!f)
        die(missing_code, "cannot open input file: " + p.string());

    std::string buf;
    char chunk[1u << 16];
    std::size_t n = 0;
    while ((n = std::fread(chunk, 1, sizeof(chunk), f)) > 0) {
        if (buf.size() + n > max_bytes) {
            std::fclose(f);
            die(EXIT_BAD_INPUT, "input file exceeds size limit: " + p.string());
        }
        buf.append(chunk, n);
    }
    std::fclose(f);
    return buf;
}

uint64_t peak_rss_bytes() {
    PROCESS_MEMORY_COUNTERS_EX counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                             sizeof(counters)) != 0)
        return static_cast<uint64_t>(counters.PeakWorkingSetSize);
    return 0;
}

}  // namespace ht
