// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/pbkdf2_test.cpp
// Purpose:       Tests of HMAC-SHA-256 and PBKDF2 against the published
//                test vectors, and of the helpers a login uses beside
//                them.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The vectors are those of RFC 4231, section 4 (HMAC-SHA-256; cases 1 to
// 4, 6 and 7, case 5 being a truncated output) and of RFC 7914, section 11
// (PBKDF2 with HMAC-SHA-256). Both RFCs are saved under
// evidence/m4/auth/, and evidence/m4/auth/scripts/check_vectors.py checks
// every value here against the saved text and against Python's hashlib.

#include <set>
#include <stdexcept>
#include <string>

#include "pbkdf2.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

struct Hmac_case {
    int number;             // the RFC's test case
    const char *key;        // hexadecimal
    const char *data;
    const char *mac;
};

const Hmac_case k_hmac_cases[] = {
    {1,
        "0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b",
        "4869205468657265",
        "b0344c61d8db38535ca8afceaf0bf12b"
        "881dc200c9833da726e9376c2e32cff7"},
    {2,
        "4a656665",
        "7768617420646f2079612077616e7420666f72206e6f7468696e673f",
        "5bdcc146bf60754e6a042426089575c7"
        "5a003f089d2739839dec58b964ec3843"},
    {3,
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
        "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd"
        "dddddddddddddddddddddddddddddddddddddddd",
        "773ea91e36800e46854db8ebd09181a7"
        "2959098b3ef8c122d9635514ced565fe"},
    {4,
        "0102030405060708090a0b0c0d0e0f10111213141516171819",
        "cdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcd"
        "cdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcd",
        "82558a389a443c0ea4cc819899f2083a"
        "85f0faa3e578f8077a2e3ff46729665b"},
    {6,
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaa",
        "54657374205573696e67204c6172676572205468616e20426c6f636b2d53"
        "697a65204b6579202d2048617368204b6579204669727374",
        "60e431591ee0b67f0d8a26aacbf5b77f"
        "8e0bc6213728c5140546040f0ee37f54"},
    {7,
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaa",
        "5468697320697320612074657374207573696e672061206c617267657220"
        "7468616e20626c6f636b2d73697a65206b657920616e642061206c617267"
        "6572207468616e20626c6f636b2d73697a6520646174612e20546865206b"
        "6579206e6565647320746f20626520686173686564206265666f72652062"
        "65696e6720757365642062792074686520484d414320616c676f72697468"
        "6d2e",
        "9b09ffa71b942fcb27635fbcd5b0e944"
        "bfdc63644f0713938a7f51535c3a35e2"},
};

// True when calling `f` throws an exception of type E.
template <typename E, typename F>
bool
throws(F f)
{
    try {
        f();
    } catch (const E &) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

}  // namespace

// Holds HMAC and PBKDF2 to the RFCs' vectors, then checks the hexadecimal
// helpers, the comparison and the random bytes.
int
main()
{
    for (const Hmac_case &c : k_hmac_cases) {
        test::check_eq(to_hex(hmac_sha256(from_hex(c.key), from_hex(c.data))),
            std::string(c.mac),
            "HMAC-SHA-256, RFC 4231 test case " + std::to_string(c.number));
    }

    // RFC 7914, section 11.
    test::check_eq(to_hex(pbkdf2_hmac_sha256("passwd", "salt", 1, 64)),
        std::string("55ac046e56e3089fec1691c22544b605"
        "f94185216dde0465e68b9d57c20dacbc"
        "49ca9cccf179b645991664b39d77ef31"
        "7c71b845b1e30bd509112041d3a19783"),
        "PBKDF2: passwd, salt, 1 iteration, 64 bytes");
    test::check_eq(to_hex(pbkdf2_hmac_sha256("Password", "NaCl", 80000, 64)),
        std::string("4ddcd8f60b98be21830cee5ef22701f9"
        "641a4418d04c0414aeff08876b34ab56"
        "a1d425a1225833549adb841b51c9b317"
        "6a272bdebba1d078478f62b397f33c8d"),
        "PBKDF2: Password, NaCl, 80000 iterations, 64 bytes");
    // A shorter key is the longer one's beginning, and a length that is
    // not a whole number of blocks is cut, not padded.
    test::check_eq(to_hex(pbkdf2_hmac_sha256("passwd", "salt", 1, 20)),
        std::string("55ac046e56e3089fec1691c22544b605f9418521"),
        "PBKDF2: 20 bytes are the first 20");
    test::check_eq(pbkdf2_hmac_sha256("passwd", "salt", 1, 33).size(),
        std::size_t(33), "PBKDF2: 33 bytes asked, 33 given");
    test::check(pbkdf2_hmac_sha256("passwd", "salt", 2, 32) !=
        pbkdf2_hmac_sha256("passwd", "salt", 1, 32),
        "PBKDF2: another count is another key");
    test::check(pbkdf2_hmac_sha256("passwd", "salt", 3, 32) !=
        pbkdf2_hmac_sha256("passwd", "salu", 3, 32),
        "PBKDF2: another salt is another key");
    test::check(throws<std::invalid_argument>([] {
        pbkdf2_hmac_sha256("p", "s", 0, 32);
    }), "PBKDF2: 0 iterations refused");
    test::check(throws<std::invalid_argument>([] {
        pbkdf2_hmac_sha256("p", "s", 1, 0);
    }), "PBKDF2: a length of 0 refused");
    test::check(throws<std::invalid_argument>([] {
        pbkdf2_hmac_sha256("p", "s", 1, 1025);
    }), "PBKDF2: a length over 1024 refused");

    test::check_eq(to_hex(std::string("\x00\x0f\xa5\xff", 4)),
        std::string("000fa5ff"), "to_hex");
    test::check(from_hex("000FA5ff") == std::string("\x00\x0f\xa5\xff", 4),
        "from_hex, either case");
    test::check(from_hex("").empty(), "from_hex of nothing");
    test::check(throws<std::invalid_argument>([] {
        from_hex("abc");
    }), "from_hex: an odd count refused");
    test::check(throws<std::invalid_argument>([] {
        from_hex("zz");
    }), "from_hex: not a digit refused");

    test::check(same_bytes("abc", "abc"), "same_bytes: equal");
    test::check(!same_bytes("abc", "abd"), "same_bytes: last differs");
    test::check(!same_bytes("xbc", "abc"), "same_bytes: first differs");
    test::check(!same_bytes("abc", "abcd"), "same_bytes: lengths differ");
    test::check(same_bytes("", ""), "same_bytes: both empty");

    // 32 random bytes are 32 bytes, differ from call to call, and are not
    // all one value.
    std::set<std::string> seen;
    for (int i = 0; i < 20; ++i) {
        const std::string r = random_bytes(32);
        test::check_eq(r.size(), std::size_t(32), "random: 32 bytes");
        seen.insert(r);
        test::check(std::set<char>(r.begin(), r.end()).size() > 4,
            "random: not 1 value repeated");
    }
    test::check_eq(seen.size(), std::size_t(20), "random: 20 different");
    test::check(random_bytes(0).empty(), "random: none asked, none given");
    return test::test_result();
}
