// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          sha256.cpp
// Purpose:       SHA-256 by FIPS 180-4: 64 rounds on each 64-byte block, with
//                the standard's constants (the fractional parts of the cube
//                roots of the first 64 primes) computed at start-up and not
//                typed in.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "sha256.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace objectica {

namespace {

// x rotated right by `by` bits, for `by` from 1 to 31.
std::uint32_t
turned(std::uint32_t x, int by)
{
    return (x >> by) | (x << (32 - by));
}

// The first 32 bits of the fractional part of a root of each of the first
// primes, which is how the standard defines its constants: cube roots of
// 64 primes for the rounds, square roots of 8 for the starting state.
// Found in integers, so no rounding of a floating root can change a bit:
// the largest n with n^power <= prime * 2^(32 * power).
std::uint32_t
root_fraction(unsigned prime, int power)
{
    // Bisection on a 40-bit value, in 128-bit products (a compiler
    // extension, which GCC and Clang both have).
    __extension__ typedef unsigned __int128 Wide;
    Wide target = prime;
    for (int i = 0; i < power; ++i) {
        target <<= 32;
    }
    std::uint64_t low = 0;
    std::uint64_t high = std::uint64_t(1) << 40;
    while (high - low > 1) {
        const std::uint64_t mid = low + (high - low) / 2;
        Wide value = mid;
        for (int i = 1; i < power; ++i) {
            value *= mid;
        }
        if (value <= target) {
            low = mid;
        } else {
            high = mid;
        }
    }
    return static_cast<std::uint32_t>(low);
}

struct Constants {
    std::uint32_t round[64];
    std::uint32_t start[8];
};

// The standard's round constants and starting state, computed once on
// first use.
const Constants &
constants()
{
    static const Constants made = [] {
        Constants c{};
        int found = 0;
        for (unsigned n = 2; found < 64; ++n) {
            bool prime = true;
            for (unsigned d = 2; d * d <= n; ++d) {
                if (n % d == 0) {
                    prime = false;
                    break;
                }
            }
            if (prime) {
                if (found < 8) {
                    c.start[found] = root_fraction(n, 2);
                }
                c.round[found] = root_fraction(n, 3);
                ++found;
            }
        }
        return c;
    }();
    return made;
}

}  // namespace

// Starts from the standard's starting state, with nothing added.
Sha256::Sha256()
{
    std::memcpy(state_, constants().start, sizeof state_);
}

// Works 1 block of 64 bytes into the state: the 64 rounds of FIPS 180-4,
// section 6.2.
void
Sha256::block(const unsigned char *bytes)
{
    const std::uint32_t *k = constants().round;
    std::uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (std::uint32_t(bytes[4 * i]) << 24) |
            (std::uint32_t(bytes[4 * i + 1]) << 16) |
            (std::uint32_t(bytes[4 * i + 2]) << 8) |
            std::uint32_t(bytes[4 * i + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        const std::uint32_t s0 = turned(w[i - 15], 7) ^
            turned(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const std::uint32_t s1 = turned(w[i - 2], 17) ^
            turned(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];
    std::uint32_t e = state_[4];
    std::uint32_t f = state_[5];
    std::uint32_t g = state_[6];
    std::uint32_t h = state_[7];
    for (int i = 0; i < 64; ++i) {
        const std::uint32_t s1 = turned(e, 6) ^ turned(e, 11) ^ turned(e, 25);
        const std::uint32_t choose = (e & f) ^ (~e & g);
        const std::uint32_t t1 = h + s1 + choose + k[i] + w[i];
        const std::uint32_t s0 = turned(a, 2) ^ turned(a, 13) ^ turned(a, 22);
        const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t t2 = s0 + majority;
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

// Adds `size` bytes to the message. Whole blocks are worked in at once,
// and what is left over is held until the next call.
void
Sha256::add(const void *data, std::size_t size)
{
    const unsigned char *bytes = static_cast<const unsigned char *>(data);
    total_ += size;
    if (pending_size_ > 0) {
        const std::size_t take = std::min(size, 64 - pending_size_);
        std::memcpy(pending_ + pending_size_, bytes, take);
        pending_size_ += take;
        bytes += take;
        size -= take;
        if (pending_size_ < 64) {
            return;
        }
        block(pending_);
        pending_size_ = 0;
    }
    while (size >= 64) {
        block(bytes);
        bytes += 64;
        size -= 64;
    }
    if (size > 0) {
        std::memcpy(pending_, bytes, size);
        pending_size_ = size;
    }
}

// Ends the digest and writes its 32 bytes to `out`. The object is not to
// be added to afterward.
void
Sha256::finish(unsigned char *out)
{
    // A 1 bit, zeros to 56 bytes past a block's start, then the length in
    // bits as 8 bytes, most significant first.
    const std::uint64_t bits = total_ * 8;
    unsigned char tail[72] = {0x80};
    const std::size_t zeros =
        (pending_size_ < 56 ? 56 : 120) - pending_size_ - 1;
    for (int i = 0; i < 8; ++i) {
        tail[1 + zeros + i] =
            static_cast<unsigned char>(bits >> (56 - 8 * i));
    }
    add(tail, 1 + zeros + 8);
    for (int i = 0; i < 8; ++i) {
        out[4 * i] = static_cast<unsigned char>(state_[i] >> 24);
        out[4 * i + 1] = static_cast<unsigned char>(state_[i] >> 16);
        out[4 * i + 2] = static_cast<unsigned char>(state_[i] >> 8);
        out[4 * i + 3] = static_cast<unsigned char>(state_[i]);
    }
}

// Ends the digest and gives it as 64 hexadecimal digits.
std::string
Sha256::hex()
{
    unsigned char bytes[32];
    finish(bytes);
    char text[65];
    for (int i = 0; i < 32; ++i) {
        std::snprintf(text + 2 * i, 3, "%02x", bytes[i]);
    }
    return text;
}

// The digest of a string's bytes, as 64 hexadecimal digits.
std::string
sha256_of(const std::string &bytes)
{
    Sha256 sum;
    sum.add(bytes.data(), bytes.size());
    return sum.hex();
}

// The digest of a file, read 1 MiB at a time. Throws std::runtime_error
// when the file cannot be opened or read to its end.
std::string
sha256_of_file(const std::string &path)
{
    std::FILE *in = std::fopen(path.c_str(), "rb");
    if (in == nullptr) {
        throw std::runtime_error(path + ": cannot be read");
    }
    Sha256 sum;
    std::vector<unsigned char> buffer(1 << 20);
    std::size_t got = 0;
    while ((got = std::fread(buffer.data(), 1, buffer.size(), in)) > 0) {
        sum.add(buffer.data(), got);
    }
    const bool failed = std::ferror(in) != 0;
    std::fclose(in);
    if (failed) {
        throw std::runtime_error(path + ": could not be read to its end");
    }
    return sum.hex();
}

}  // namespace objectica
