// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          designation.hpp
// Purpose:       The Minor Planet Center's packed designations of minor
//                planets and its packed dates, turned into readable form
//                and back. The rules are those of the MPC's pages "Packed
//                Provisional and Permanent Designations", "Provisional
//                Designations" (the extended form) and "Packed Dates";
//                every worked example on those pages is a test case.
//                Comets and natural satellites are not handled here.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace objectica {

// The largest number the 5-character packed form can hold ("~zzzz").
// The MPC's pages describe nothing beyond it.
constexpr long k_largest_packed_number = 15396335;

// A numbered minor planet: "00001" is 1, "A0345" is 100345, "~000z" is
// 620061. No value for text that is not a packed number.
std::optional<long> unpack_number(std::string_view packed);
// The 5 packed characters of a number from 1 to k_largest_packed_number. No
// value outside that range.
std::optional<std::string> pack_number(long number);

// A provisional designation: "J95X00A" is "1995 XA", "K08Aa0A" is
// "2008 AA360", "PLS2040" is "2040 P-L", and in the extended form for
// more than 15500 designations in a half-month, "_QC0000" is
// "2026 CA620". No value for anything else, comet designations included.
std::optional<std::string> unpack_provisional(std::string_view packed);
// The 7 packed characters of a readable provisional designation. No value for
// text that is not one or that no packed form can hold.
std::optional<std::string> pack_provisional(std::string_view unpacked);

// Either kind, as the first 7 columns of an orbit record hold them
// (surrounding blanks allowed). A number comes back as its digits.
std::optional<std::string> unpack_designation(std::string_view packed);

// From what a person types: "433", "(433)", "2014 HK714", or a packed
// form already. No value when it is none of these.
std::optional<std::string> pack_designation(std::string_view text);

// A packed date of 5 characters, as an orbit's epoch is given: "K2669"
// is 2026-06-09. The Julian date of that day at 0h (it ends in .5) in
// whatever time scale the field is defined in. Fractions of a day, which
// the MPC appends as further digits, are not read.
std::optional<double> unpack_date_jd(std::string_view packed);

}  // namespace objectica
