// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          sha256_test.cpp
// Purpose:       Tests of sha256.cpp against digests computed by Python's
//                hashlib and the system's sha256sum on the same bytes: the
//                standard's 3 examples, lengths either side of the padding
//                boundaries, and 3 MB added in uneven pieces.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cstdio>
#include <stdexcept>
#include <string>

#include "sha256.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

struct Pattern_case {
    int length;
    const char *digest;
};

// Bytes (7 i + 3) mod 251 for i from 0, at lengths around the 56 and 64
// byte boundaries where the padding changes.
const Pattern_case k_patterns[] = {
    {55, "1deace58c745f3ecadde68a5923f494c3703fa73f0306483ccb898a5826e8d70"},
    {56, "06dbe23685750e4d3881ded95047abaf93fa8f9c5d3501dc57c717a72ff1398e"},
    {57, "011f4bced20a249afb834d24b3e4eca31ad5ea2bdd1d8a1a564c2d2410398e69"},
    {63, "47fb38b12335c9298d09280515c0666489a189d1554bb0ac1a0740806ce9d8b6"},
    {64, "dfa798724b1a8014994f363e5da7474ed26ce3757fb29e07aa47ad5a9352d37b"},
    {65, "dd2eab5a5507d7717c63ce953d9ac61752c21e664425ad1227054722a0d97f69"},
    {119, "c6e0f435df5d7d265baacca31e0602c00aa22fa6d3819aed664649294c743756"},
    {120, "17eb8960823a644bde3065620bb9d45931fe8993fd8eb692a17aff0fd725db6a"},
    {1000, "a9425c416f534025a4e2422bd14adba4ec3d4a68d10c3329be8df612964d2b6e"},
};

// The digests of no bytes, "abc" and the standard's 56-byte example.
void
test_examples()
{
    test::check_eq(sha256_of(""), std::string(
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"),
        "no bytes");
    test::check_eq(sha256_of("abc"), std::string(
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"),
        "abc");
    test::check_eq(sha256_of(
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
        std::string(
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"),
        "the standard's 56-byte example");
}

// The digest of each pattern in k_patterns, at lengths either side of the
// padding boundaries.
void
test_lengths()
{
    for (const Pattern_case &c : k_patterns) {
        std::string bytes;
        for (int i = 0; i < c.length; ++i) {
            bytes.push_back(static_cast<char>((i * 7 + 3) % 251));
        }
        test::check_eq(sha256_of(bytes), std::string(c.digest),
            "pattern of " + std::to_string(c.length) + " bytes");
    }
}

// 3000001 bytes added in pieces of growing size, and the same bytes written
// to a file in `dir`, must both give the reference digest. A file that is
// not there is refused.
void
test_pieces_and_file(const std::string &dir)
{
    // 3000001 bytes (31 i + 7) mod 253, added in pieces of growing size,
    // and the same bytes from a file.
    std::string bytes;
    bytes.reserve(3000001);
    for (int i = 0; i < 3000001; ++i) {
        bytes.push_back(static_cast<char>((i * 31LL + 7) % 253));
    }
    const std::string want =
        "0559f5d20ec66e2629d74eb5a4a7ed7a9446d47731000d4bec137234820a20d7";
    Sha256 sum;
    std::size_t at = 0;
    std::size_t piece = 1;
    while (at < bytes.size()) {
        const std::size_t take = std::min(piece, bytes.size() - at);
        sum.add(bytes.data() + at, take);
        at += take;
        piece = piece * 3 + 1;
    }
    test::check_eq(sum.hex(), want, "3 MB in uneven pieces");
    const std::string path = dir + "/sha256_test.bin";
    std::FILE *out = std::fopen(path.c_str(), "wb");
    test::check(out != nullptr, "the scratch file opens");
    if (out == nullptr) {
        return;
    }
    std::fwrite(bytes.data(), 1, bytes.size(), out);
    std::fclose(out);
    test::check_eq(sha256_of_file(path), want, "3 MB from a file");
    std::remove(path.c_str());
    bool threw = false;
    try {
        sha256_of_file(dir + "/no_such_file.bin");
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a file that is not there is refused");
}

}  // namespace

// Runs the SHA-256 tests; the first argument, if given, is the folder for
// the scratch file (default the current folder).
int
main(int argc, char **argv)
{
    test_examples();
    test_lengths();
    test_pieces_and_file(argc > 1 ? argv[1] : ".");
    return test::test_result();
}
