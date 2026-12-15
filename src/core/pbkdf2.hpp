// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/core/pbkdf2.hpp
// Purpose:       What a login needs of cryptography: HMAC-SHA-256,
//                PBKDF2 over it, random bytes from the system, and a
//                comparison that takes the same time whatever differs.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Sources, saved under evidence/m4/auth/:
//   HMAC: RFC 2104 as restated with test vectors for SHA-256 in RFC 4231
//   (rfc4231.txt). HMAC(K, m) = H((K' xor opad) || H((K' xor ipad) || m)),
//   with K' the key padded with zeros to the hash's 64-byte block, or its
//   hash when the key is longer than a block; ipad is 0x36 and opad 0x5c
//   repeated.
//   PBKDF2: RFC 8018, section 5.2 (rfc8018.txt). Block i of the derived key
//   is U_1 xor U_2 xor ... xor U_c, with U_1 = PRF(P, S || INT(i)) and
//   U_j = PRF(P, U_{j-1}); INT(i) is i as 4 bytes, most significant first,
//   counting from 1.
//   Test vectors for PBKDF2 with HMAC-SHA-256: RFC 7914, section 11
//   (rfc7914.txt).
//
// The tests hold both to those vectors, and
// evidence/m4/auth/scripts/check_vectors.py checks the vectors in the test
// against the saved RFCs and against Python's hashlib.
//
// The 2 keyed blocks of HMAC are hashed once and their states reused for
// every iteration, so an iteration costs 2 hash blocks.
#pragma once

#include <cstddef>
#include <string>

namespace objectica {

// HMAC-SHA-256 of `message` under `key`: 32 bytes.
std::string hmac_sha256(const std::string &key, const std::string &message);

// PBKDF2 with HMAC-SHA-256: `length` bytes derived from `password` and
// `salt` by `iterations` rounds. Throws std::invalid_argument when
// iterations is under 1 or length is 0 or over 1024.
std::string pbkdf2_hmac_sha256(const std::string &password,
    const std::string &salt, long iterations, std::size_t length);

// `count` bytes from the operating system's source of randomness
// (getrandom). Throws std::runtime_error if the system gives none.
std::string random_bytes(std::size_t count);

// Bytes as lower-case hexadecimal digits, 2 to a byte.
std::string to_hex(const std::string &bytes);

// Hexadecimal digits back to bytes. Throws std::invalid_argument for an
// odd number of digits or a character that is not one.
std::string from_hex(const std::string &hex);

// True when the 2 hold the same bytes. The time taken depends on their
// lengths and not on where they first differ.
bool same_bytes(const std::string &a, const std::string &b);

}  // namespace objectica
