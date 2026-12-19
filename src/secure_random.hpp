#pragma once
// Cryptographically secure random bytes from the operating system.
#include <cstddef>
#include <cstdio>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <windows.h>
extern "C" BOOLEAN NTAPI SystemFunction036(PVOID buffer, ULONG length);  // RtlGenRandom
#ifdef _MSC_VER
#pragma comment(lib, "advapi32.lib")
#endif
#else
#include <unistd.h>
#include <sys/random.h>
#endif

namespace lucy {

inline std::string secure_random_bytes(std::size_t count) {
    std::string out(count, '\0');
#ifdef _WIN32
    std::size_t done = 0;
    while (done < count) {
        const ULONG chunk = static_cast<ULONG>(std::min<std::size_t>(count - done, 1u << 20));
        if (!SystemFunction036(&out[done], chunk)) throw std::runtime_error("CryptoError: the system random generator failed");
        done += chunk;
    }
#else
    std::size_t done = 0;
    while (done < count) {
        const std::size_t chunk = count - done < 256 ? count - done : 256;  // getentropy limit
        if (getentropy(&out[done], chunk) != 0) {
            std::FILE* file = std::fopen("/dev/urandom", "rb");
            if (!file) throw std::runtime_error("CryptoError: the system random generator failed");
            const std::size_t got = std::fread(&out[done], 1, count - done, file);
            std::fclose(file);
            if (got != count - done) throw std::runtime_error("CryptoError: the system random generator failed");
            return out;
        }
        done += chunk;
    }
#endif
    return out;
}

inline std::string secure_random_hex(std::size_t byte_count) {
    static const char digits[] = "0123456789abcdef";
    const std::string bytes = secure_random_bytes(byte_count);
    std::string out;
    out.reserve(bytes.size() * 2);
    for (unsigned char c : bytes) { out.push_back(digits[c >> 4]); out.push_back(digits[c & 15]); }
    return out;
}

} // namespace lucy
