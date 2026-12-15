// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          sha256.hpp
// Purpose:       The SHA-256 digest of a file or of bytes in memory, as 64
//                lower-case hexadecimal digits. Written from the algorithm of
//                FIPS 180-4, section 6.2; the test holds it to digests computed
//                by the system's sha256sum.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace objectica {

class Sha256 {
public:
    // An empty message, ready for add().
    Sha256();
    // Adds `size` bytes at `data` to the message; may be called any number
    // of times.
    void add(const void *data, std::size_t size);
    // Ends the digest and writes its 32 bytes to `out`, the most
    // significant byte of each word first. Call once, and add nothing
    // afterward.
    void finish(unsigned char *out);
    // The digest of everything added. The object is spent afterward.
    std::string hex();

private:
    // Works 1 block of 64 bytes into the state.
    void block(const unsigned char *bytes);

    std::uint32_t state_[8];
    unsigned char pending_[64];
    std::size_t pending_size_ = 0;
    std::uint64_t total_ = 0;       // bytes added
};

// The digest of a string's bytes, as 64 lower-case hexadecimal digits.
std::string sha256_of(const std::string &bytes);

// Throws std::runtime_error when the file cannot be read.
std::string sha256_of_file(const std::string &path);

}  // namespace objectica
