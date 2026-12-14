// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          designation.cpp
// Purpose:       Packing and unpacking of minor planet designations and
//                packed dates. Rules and sources are named in
//                designation.hpp.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "designation.hpp"

#include <cstdio>

#include "time_scales.hpp"
#include "utc_time.hpp"

namespace objectica {

namespace {

// The MPC's base-62 digits: 0-9, then A-Z (10 to 35), then a-z (36 to 61).
int
base62_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'A' && c <= 'Z') {
        return c - 'A' + 10;
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 36;
    }
    return -1;
}

// The base-62 digit for a value of 0 to 61, which is not checked.
char
base62_digit(int value)
{
    if (value < 10) {
        return static_cast<char>('0' + value);
    }
    if (value < 36) {
        return static_cast<char>('A' + value - 10);
    }
    return static_cast<char>('a' + value - 36);
}

// True for a decimal digit.
bool
is_digit(char c)
{
    return c >= '0' && c <= '9';
}

// The value of `text` if it is all decimal digits, else -1.
long
decimal_value(std::string_view text)
{
    if (text.empty() || text.size() > 9) {
        return -1;
    }
    long value = 0;
    for (char c : text) {
        if (!is_digit(c)) {
            return -1;
        }
        value = value * 10 + (c - '0');
    }
    return value;
}

// 4 base-62 digits, or -1.
long
base62_value4(std::string_view text)
{
    long value = 0;
    for (char c : text) {
        const int digit = base62_value(c);
        if (digit < 0) {
            return -1;
        }
        value = value * 62 + digit;
    }
    return value;
}

// The low 4 base-62 digits of `value`, with leading zeros.
std::string
base62_text4(long value)
{
    std::string out(4, '0');
    for (int i = 3; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] =
            base62_digit(static_cast<int>(value % 62));
        value /= 62;
    }
    return out;
}

// Half-month letters run A to Y without I.
bool
is_half_month(char c)
{
    return c >= 'A' && c <= 'Y' && c != 'I';
}

// The second letter runs A to Z without I: its place, 0 to 24, or -1.
int
order_index(char c)
{
    if (c < 'A' || c > 'Z' || c == 'I') {
        return -1;
    }
    return c < 'I' ? c - 'A' : c - 'A' - 1;
}

// The second letter for a place of 0 to 24: the inverse of order_index.
char
order_letter(int index)
{
    const char c = static_cast<char>('A' + index);
    return c >= 'I' ? static_cast<char>(c + 1) : c;
}

// The 4 survey codes: packed prefix and unpacked suffix.
struct Survey {
    const char *packed;
    const char *unpacked;
};

constexpr Survey k_surveys[] = {
    {"PLS", "P-L"}, {"T1S", "T-1"}, {"T2S", "T-2"}, {"T3S", "T-3"},
};

// In the extended form the 4 digits hold the order in the half-month
// less this; the old form covers the first 15500.
constexpr long k_extended_offset = 15501;
constexpr long k_letters_per_cycle = 25;
// The largest cycle count the old form holds ("z9").
constexpr long k_largest_old_cycle = 619;

// `text` without its leading and trailing blanks.
std::string_view
trimmed(std::string_view text)
{
    while (!text.empty() && text.front() == ' ') {
        text.remove_prefix(1);
    }
    while (!text.empty() && text.back() == ' ') {
        text.remove_suffix(1);
    }
    return text;
}

}  // namespace

// The number 5 packed characters stand for: "~" and 4 base-62 digits, or a
// base-62 digit for the ten-thousands and 4 decimal digits. No value for any
// other text or for 0.
std::optional<long>
unpack_number(std::string_view packed)
{
    if (packed.size() != 5) {
        return std::nullopt;
    }
    if (packed[0] == '~') {
        const long value = base62_value4(packed.substr(1));
        if (value < 0) {
            return std::nullopt;
        }
        return value + 620000;
    }
    const int lead = base62_value(packed[0]);
    const long rest = decimal_value(packed.substr(1));
    if (lead < 0 || rest < 0 || lead * 10000L + rest < 1) {
        return std::nullopt;
    }
    return lead * 10000L + rest;
}

// The 5 packed characters of a number from 1 to k_largest_packed_number; no
// value outside that range.
std::optional<std::string>
pack_number(long number)
{
    if (number < 1 || number > k_largest_packed_number) {
        return std::nullopt;
    }
    char text[8];
    if (number < 100000) {
        std::snprintf(text, sizeof text, "%05ld", number);
        return std::string(text);
    }
    if (number < 620000) {
        std::snprintf(text, sizeof text, "%c%04ld",
            base62_digit(static_cast<int>(number / 10000)), number % 10000);
        return std::string(text);
    }
    return "~" + base62_text4(number - 620000);
}

// The readable form of 7 packed characters: a survey designation, the extended
// form, or the form with a century letter. No value otherwise.
std::optional<std::string>
unpack_provisional(std::string_view packed)
{
    if (packed.size() != 7) {
        return std::nullopt;
    }
    for (const Survey &survey : k_surveys) {
        if (packed.substr(0, 3) == survey.packed) {
            const long number = decimal_value(packed.substr(3));
            if (number < 0) {
                return std::nullopt;
            }
            return std::to_string(number) + " " + survey.unpacked;
        }
    }
    char text[32];
    if (packed[0] == '_') {
        // Extended: '_', a letter for the year after 2000, the half-month,
        // and 4 base-62 digits.
        const int year = base62_value(packed[1]);
        const long value = base62_value4(packed.substr(3));
        if (packed[1] < 'A' || packed[1] > 'Z' ||
            !is_half_month(packed[2]) || value < 0) {
            return std::nullopt;
        }
        const long order = value + k_extended_offset;   // 1-based
        std::snprintf(text, sizeof text, "%d %c%c%ld", 2000 + year,
            packed[2], order_letter(static_cast<int>(
            (order - 1) % k_letters_per_cycle)),
            (order - 1) / k_letters_per_cycle);
        return std::string(text);
    }
    // Century letter (I = 18, J = 19, K = 20), 2 digits of the year, the
    // half-month, the cycle count (a base-62 digit for the tens, then a
    // decimal digit), and the second letter.
    const int century = base62_value(packed[0]);
    const int tens = base62_value(packed[4]);
    if (packed[0] < 'A' || packed[0] > 'Z' || !is_digit(packed[1]) ||
        !is_digit(packed[2]) || !is_half_month(packed[3]) || tens < 0 ||
        !is_digit(packed[5]) || order_index(packed[6]) < 0) {
        return std::nullopt;
    }
    const int year = century * 100 + (packed[1] - '0') * 10 +
        (packed[2] - '0');
    const int cycle = tens * 10 + (packed[5] - '0');
    if (cycle == 0) {
        std::snprintf(text, sizeof text, "%d %c%c", year, packed[3],
            packed[6]);
    } else {
        std::snprintf(text, sizeof text, "%d %c%c%d", year, packed[3],
            packed[6], cycle);
    }
    return std::string(text);
}

// The 7 packed characters of a readable provisional designation, in the
// extended form when the cycle count is above k_largest_old_cycle. No value
// for text that is not a designation or that neither form can hold.
std::optional<std::string>
pack_provisional(std::string_view unpacked)
{
    const std::size_t space = unpacked.find(' ');
    if (space == std::string_view::npos) {
        return std::nullopt;
    }
    const long first = decimal_value(unpacked.substr(0, space));
    const std::string_view rest = unpacked.substr(space + 1);
    if (first < 0) {
        return std::nullopt;
    }
    char text[16];
    for (const Survey &survey : k_surveys) {
        if (rest == survey.unpacked) {
            if (first > 9999) {
                return std::nullopt;
            }
            std::snprintf(text, sizeof text, "%s%04ld", survey.packed,
                first);
            return std::string(text);
        }
    }
    if (rest.size() < 2 || !is_half_month(rest[0]) ||
        order_index(rest[1]) < 0 || first < 1800 || first > 6199) {
        return std::nullopt;
    }
    long cycle = 0;
    if (rest.size() > 2) {
        cycle = decimal_value(rest.substr(2));
        if (cycle < 0) {
            return std::nullopt;
        }
    }
    if (cycle <= k_largest_old_cycle) {
        std::snprintf(text, sizeof text, "%c%02ld%c%c%ld%c",
            base62_digit(static_cast<int>(first / 100)), first % 100,
            rest[0], base62_digit(static_cast<int>(cycle / 10)), cycle % 10,
            rest[1]);
        return std::string(text);
    }
    // Extended form: years 2010 to 2035 only ("Z" is 35, and the MPC does
    // not apply it to objects discovered before 2010).
    const long value = cycle * k_letters_per_cycle + order_index(rest[1]) +
        1 - k_extended_offset;
    if (first < 2010 || first > 2035 || value > 62L * 62 * 62 * 62 - 1) {
        return std::nullopt;
    }
    return std::string("_") + base62_digit(static_cast<int>(first - 2000)) +
        rest[0] + base62_text4(value);
}

// After trimming blanks: 5 characters are read as a packed number and returned
// as its digits, anything else as a packed provisional designation.
std::optional<std::string>
unpack_designation(std::string_view packed)
{
    packed = trimmed(packed);
    if (packed.size() == 5) {
        const std::optional<long> number = unpack_number(packed);
        if (!number) {
            return std::nullopt;
        }
        return std::to_string(*number);
    }
    return unpack_provisional(packed);
}

// Packs a number (parentheses allowed) or a provisional designation holding a
// space; text that already unpacks is returned as it is. No value otherwise.
std::optional<std::string>
pack_designation(std::string_view text)
{
    text = trimmed(text);
    if (text.size() > 2 && text.front() == '(' && text.back() == ')') {
        text = text.substr(1, text.size() - 2);
    }
    const long number = decimal_value(text);
    if (number >= 0) {
        // 5 digits with a leading 0 are a packed number already.
        return pack_number(number);
    }
    if (text.find(' ') != std::string_view::npos) {
        return pack_provisional(text);
    }
    if (unpack_designation(text)) {
        return std::string(text);
    }
    return std::nullopt;
}

// The Julian date of 0h of a 5-character packed date. No value for text that
// is malformed or that parse_utc refuses as a date.
std::optional<double>
unpack_date_jd(std::string_view packed)
{
    if (packed.size() != 5 || packed[0] < 'A' || packed[0] > 'Z' ||
        !is_digit(packed[1]) || !is_digit(packed[2])) {
        return std::nullopt;
    }
    const int year = base62_value(packed[0]) * 100 + (packed[1] - '0') * 10 +
        (packed[2] - '0');
    const int month = base62_value(packed[3]);
    const int day = base62_value(packed[4]);
    if (month < 1 || month > 12 || day < 1 || day > 31) {
        return std::nullopt;
    }
    char text[32];
    std::snprintf(text, sizeof text, "%04d-%02d-%02dT00:00:00", year, month,
        day);
    // Calendar arithmetic only: the date is not a UTC instant.
    const std::optional<Utc_time> midnight = parse_utc(text);
    if (!midnight) {
        return std::nullopt;
    }
    const Julian_date date = utc_julian_date(*midnight);
    return date.day + date.fraction;
}

}  // namespace objectica
