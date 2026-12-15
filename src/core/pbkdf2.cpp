// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/core/pbkdf2.cpp
// Purpose:       HMAC-SHA-256, PBKDF2 over it, random bytes from the
//                system, and a comparison in constant time.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "pbkdf2.hpp"

#include <cerrno>
#include <stdexcept>

#include <sys/random.h>

#include "sha256.hpp"

namespace objectica {

namespace {

const std::size_t k_block = 64;     // bytes in a SHA-256 block
const std::size_t k_digest = 32;    // bytes in a SHA-256 digest

// The 2 hash states HMAC starts from for a key: the inner one has taken
// the key xor ipad, the outer the key xor opad.
struct Hmac_key {
    Sha256 inner;
    Sha256 outer;
};

// Prepares the 2 states for `key`.
Hmac_key
hmac_key(const std::string &key)
{
    unsigned char padded[k_block] = {0};
    if (key.size() > k_block) {
        Sha256 h;
        h.add(key.data(), key.size());
        h.finish(padded);
    } else {
        for (std::size_t i = 0; i < key.size(); ++i) {
            padded[i] = static_cast<unsigned char>(key[i]);
        }
    }
    unsigned char ipad[k_block];
    unsigned char opad[k_block];
    for (std::size_t i = 0; i < k_block; ++i) {
        ipad[i] = padded[i] ^ 0x36;
        opad[i] = padded[i] ^ 0x5c;
    }
    Hmac_key out;
    out.inner.add(ipad, k_block);
    out.outer.add(opad, k_block);
    return out;
}

// HMAC of `size` bytes at `message` under a prepared key, into `out`.
void
hmac_with(const Hmac_key &key, const unsigned char *message,
    std::size_t size, unsigned char *out)
{
    Sha256 inner = key.inner;
    inner.add(message, size);
    unsigned char middle[k_digest];
    inner.finish(middle);
    Sha256 outer = key.outer;
    outer.add(middle, k_digest);
    outer.finish(out);
}

}  // namespace

// HMAC-SHA-256 of a message.
std::string
hmac_sha256(const std::string &key, const std::string &message)
{
    unsigned char out[k_digest];
    hmac_with(hmac_key(key),
        reinterpret_cast<const unsigned char *>(message.data()),
        message.size(), out);
    return std::string(reinterpret_cast<const char *>(out), k_digest);
}

// PBKDF2, block by block, each the xor of its chain of HMACs.
std::string
pbkdf2_hmac_sha256(const std::string &password, const std::string &salt,
    long iterations, std::size_t length)
{
    if (iterations < 1) {
        throw std::invalid_argument("pbkdf2: at least 1 iteration");
    }
    if (length == 0 || length > 1024) {
        throw std::invalid_argument("pbkdf2: a length from 1 to 1024");
    }
    const Hmac_key key = hmac_key(password);
    std::string derived;
    derived.reserve(length + k_digest);
    for (std::uint32_t block = 1; derived.size() < length; ++block) {
        std::string first = salt;
        first.push_back(static_cast<char>(block >> 24));
        first.push_back(static_cast<char>(block >> 16));
        first.push_back(static_cast<char>(block >> 8));
        first.push_back(static_cast<char>(block));
        unsigned char u[k_digest];
        unsigned char sum[k_digest];
        hmac_with(key, reinterpret_cast<const unsigned char *>(first.data()),
            first.size(), u);
        for (std::size_t i = 0; i < k_digest; ++i) {
            sum[i] = u[i];
        }
        for (long round = 1; round < iterations; ++round) {
            hmac_with(key, u, k_digest, u);
            for (std::size_t i = 0; i < k_digest; ++i) {
                sum[i] ^= u[i];
            }
        }
        derived.append(reinterpret_cast<const char *>(sum), k_digest);
    }
    derived.resize(length);
    return derived;
}

// Asks the system until it has given every byte.
std::string
random_bytes(std::size_t count)
{
    std::string out(count, '\0');
    std::size_t have = 0;
    while (have < count) {
        const ssize_t got = getrandom(out.data() + have, count - have, 0);
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::runtime_error("the system gave no random bytes");
        }
        have += static_cast<std::size_t>(got);
    }
    return out;
}

// 2 hexadecimal digits to a byte.
std::string
to_hex(const std::string &bytes)
{
    static const char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(2 * bytes.size());
    for (const char c : bytes) {
        const unsigned char u = static_cast<unsigned char>(c);
        out.push_back(digits[u >> 4]);
        out.push_back(digits[u & 15]);
    }
    return out;
}

// Hexadecimal digits to bytes, upper or lower case.
std::string
from_hex(const std::string &hex)
{
    if (hex.size() % 2 != 0) {
        throw std::invalid_argument("an odd number of hexadecimal digits");
    }
    const auto value = [](char c) -> int {
        if (c >= '0' && c <= '9') {
            return c - '0';
        }
        if (c >= 'a' && c <= 'f') {
            return c - 'a' + 10;
        }
        if (c >= 'A' && c <= 'F') {
            return c - 'A' + 10;
        }
        throw std::invalid_argument("not a hexadecimal digit");
    };
    std::string out;
    out.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        out.push_back(static_cast<char>(value(hex[i]) * 16 +
            value(hex[i + 1])));
    }
    return out;
}

// Compares every byte whatever the earlier ones were.
bool
same_bytes(const std::string &a, const std::string &b)
{
    if (a.size() != b.size()) {
        return false;
    }
    unsigned char differ = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        differ |= static_cast<unsigned char>(a[i]) ^
            static_cast<unsigned char>(b[i]);
    }
    return differ == 0;
}

}  // namespace objectica
