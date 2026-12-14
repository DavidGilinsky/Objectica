// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          designation_test.cpp
// Purpose:       Tests of packed designations and packed dates: every
//                worked example on the MPC's pages, both ways, and text
//                that must be refused.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <string>

#include "designation.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// Packed numbers unpack and pack again to the rows listed, the 2 ends of each
// range among them, and 0, a number beyond ~zzzz and malformed text are
// refused.
void
test_numbers()
{
    // "Packed Provisional and Permanent Designations", and the 2 ends of
    // each range.
    struct Row {
        const char *packed;
        long number;
    };
    const Row rows[] = {
        {"03202", 3202}, {"50000", 50000}, {"A0345", 100345},
        {"a0017", 360017}, {"K3289", 203289}, {"~0000", 620000},
        {"~000z", 620061}, {"~AZaz", 3140113}, {"~zzzz", 15396335},
        {"00001", 1}, {"99999", 99999}, {"A0000", 100000},
        {"z9999", 619999},
    };
    for (const Row &row : rows) {
        test::check_eq(unpack_number(row.packed).value_or(-1), row.number,
            std::string("unpack ") + row.packed);
        test::check_eq(pack_number(row.number).value_or("?"),
            std::string(row.packed), std::string("pack to ") + row.packed);
    }
    test::check(!pack_number(0).has_value(), "0 is not a number");
    test::check(!pack_number(k_largest_packed_number + 1).has_value(),
        "nothing beyond ~zzzz");
    test::check(!unpack_number("00000").has_value(), "00000 is refused");
    test::check(!unpack_number("0320").has_value(), "4 characters");
    test::check(!unpack_number("A03x5").has_value(), "a letter inside");
    test::check(!unpack_number("~00-0").has_value(), "not base 62");
}

// Provisional designations pack and unpack both ways in the old, survey and
// extended forms. Comets, half-months I and Z, a second letter I, malformed
// text and the extended form outside 2010 to 2035 or beyond zzzz are refused.
void
test_provisional()
{
    // The same 2 pages: old form, survey designations, and the extended
    // form of the "Provisional Designations" page.
    struct Row {
        const char *packed;
        const char *unpacked;
    };
    const Row rows[] = {
        {"J95X00A", "1995 XA"}, {"J95X01L", "1995 XL1"},
        {"J95F13B", "1995 FB13"}, {"J98SA8Q", "1998 SQ108"},
        {"J98SC7V", "1998 SV127"}, {"J98SG2S", "1998 SS162"},
        {"K99AJ3Z", "2099 AZ193"}, {"K08Aa0A", "2008 AA360"},
        {"K07Tf8A", "2007 TA418"}, {"PLS2040", "2040 P-L"},
        {"T1S3138", "3138 T-1"}, {"T2S1010", "1010 T-2"},
        {"T3S4101", "4101 T-3"}, {"K26Cz9Z", "2026 CZ619"},
        {"_QC0000", "2026 CA620"}, {"_QC0aEM", "2026 CZ6190"},
        {"_QCzzzz", "2026 CL591673"}, {"_PD0000", "2025 DA620"},
        {"_QD000N", "2026 DY620"}, {"_SEZZZZ", "2028 EA339749"},
        {"_TFzzzz", "2029 FL591673"}, {"K23B00A", "2023 BA"},
        {"K24C03Z", "2024 CZ3"}, {"K25Dz9Z", "2025 DZ619"},
        // In the MPC's files, for an object of 2014.
        {"_EH00c3", "2014 HK714"},
    };
    for (const Row &row : rows) {
        test::check_eq(unpack_provisional(row.packed).value_or("?"),
            std::string(row.unpacked), std::string("unpack ") + row.packed);
        test::check_eq(pack_provisional(row.unpacked).value_or("?"),
            std::string(row.packed), std::string("pack ") + row.unpacked);
    }

    // Comet designations share the layout but end in a digit or a small
    // letter; they are not read here.
    test::check(!unpack_provisional("J95A010").has_value(), "a comet");
    test::check(!unpack_provisional("J94P01b").has_value(),
        "a comet fragment");
    // There is no half-month I or Z, and no second letter I.
    test::check(!unpack_provisional("K23I00A").has_value(), "half-month I");
    test::check(!unpack_provisional("K23Z00A").has_value(), "half-month Z");
    test::check(!unpack_provisional("K23B00I").has_value(), "second letter I");
    test::check(!pack_provisional("2023 IA").has_value(), "pack half-month I");
    test::check(!pack_provisional("2023 B").has_value(), "1 letter");
    test::check(!pack_provisional("2023BA").has_value(), "no space");
    // The extended form covers 2010 to 2035 and stops at zzzz.
    test::check(!pack_provisional("2009 CA620").has_value(), "before 2010");
    test::check(!pack_provisional("2036 CA620").has_value(), "after 2035");
    test::check(!pack_provisional("2026 CM591673").has_value(),
        "beyond _QCzzzz");
}

// unpack_designation and pack_designation take either kind: a number
// (blank-padded, or in parentheses), a provisional designation, or one packed
// already. A blank field and a name are refused.
void
test_either_kind()
{
    test::check_eq(unpack_designation("00433  ").value_or("?"),
        std::string("433"), "a number in a 7-column field");
    test::check_eq(unpack_designation("K14H00K").value_or("?"),
        std::string("2014 HK"), "a provisional designation");
    test::check(!unpack_designation("       ").has_value(), "blank");

    test::check_eq(pack_designation("433").value_or("?"),
        std::string("00433"), "digits");
    test::check_eq(pack_designation("(620055)").value_or("?"),
        std::string("~000t"), "a number in parentheses");
    test::check_eq(pack_designation(" 2014 HK714 ").value_or("?"),
        std::string("_EH00c3"), "a provisional designation");
    test::check_eq(pack_designation("K08Aa0A").value_or("?"),
        std::string("K08Aa0A"), "packed already");
    test::check(!pack_designation("Ceres").has_value(), "a name");
}

// unpack_date_jd gives the Julian date of 5 packed dates, and refuses month 13,
// day 0 and a text of 4 characters.
void
test_dates()
{
    // "Packed Dates". The Julian dates are from the calendar: 2000-01-01
    // 0h is 2451544.5.
    test::check_eq(unpack_date_jd("K0011").value_or(0.0), 2451544.5,
        "2000-01-01");
    test::check_eq(unpack_date_jd("J961A").value_or(0.0), 2450092.5,
        "1996 Jan. 10");
    test::check_eq(unpack_date_jd("J969U").value_or(0.0), 2450356.5,
        "1996 Sept. 30");
    test::check_eq(unpack_date_jd("K01AM").value_or(0.0), 2452204.5,
        "2001 Oct. 22");
    test::check_eq(unpack_date_jd("K2669").value_or(0.0), 2461200.5,
        "2026 June 9, the epoch of the current orbit file");
    test::check(!unpack_date_jd("K26D9").has_value(), "month 13");
    test::check(!unpack_date_jd("K2660").has_value(), "day 0");
    test::check(!unpack_date_jd("K266").has_value(), "4 characters");
}

}  // namespace

// Runs the tests of packed numbers, provisional designations and dates. Takes
// no arguments.
int
main()
{
    test_numbers();
    test_provisional();
    test_either_kind();
    test_dates();
    return test::test_result();
}
