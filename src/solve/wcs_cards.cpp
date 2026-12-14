// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          wcs_cards.cpp
// Purpose:       A plate solution as FITS header cards, in the standard
//                keywords other software reads (tangent plane with SIP
//                distortion), and back from a header.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "wcs_cards.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>

namespace objectica {

namespace {

// A card holding a number, written with 16 significant digits.
Card
number_card(const std::string &key, double value, const std::string &comment)
{
    char buffer[40];
    std::snprintf(buffer, sizeof buffer, "%.15e", value);
    Card card;
    card.key = key;
    card.value = buffer;
    card.comment = comment;
    return card;
}

// A card holding a whole number.
Card
count_card(const std::string &key, long value, const std::string &comment)
{
    Card card;
    card.key = key;
    card.value = std::to_string(value);
    card.comment = comment;
    return card;
}

// A card holding text, marked as a string.
Card
text_card(const std::string &key, const std::string &value,
    const std::string &comment)
{
    Card card;
    card.key = key;
    card.value = value;
    card.comment = comment;
    card.is_string = true;
    return card;
}

// A card holding a logical value, T or F.
Card
flag_card(const std::string &key, bool value, const std::string &comment)
{
    Card card;
    card.key = key;
    card.value = value ? "T" : "F";
    card.comment = comment;
    return card;
}

// A_2_0 and the like: `stem`, then the powers of u and of v.
std::string
term_key(const char *stem, int p, int q)
{
    return std::string(stem) + "_" + std::to_string(p) + "_" +
        std::to_string(q);
}

// True for A_p_q, B_p_q, AP_p_q and BP_p_q.
bool
is_term_key(const std::string &key)
{
    std::size_t at = 0;
    if (key.compare(0, 3, "AP_") == 0 || key.compare(0, 3, "BP_") == 0) {
        at = 3;
    } else if (key.compare(0, 2, "A_") == 0 ||
        key.compare(0, 2, "B_") == 0) {
        at = 2;
    } else {
        return false;
    }
    return key.size() == at + 3 &&
        std::isdigit(static_cast<unsigned char>(key[at])) != 0 &&
        key[at + 1] == '_' &&
        std::isdigit(static_cast<unsigned char>(key[at + 2])) != 0;
}

}  // namespace

// The tangent-plane keywords, then the SIP terms when the order is 2 or
// more, then the reverse terms when there are any.
std::vector<Card>
wcs_cards(const Sky_wcs &wcs)
{
    const bool sip = wcs.order >= 2;
    const Linear_wcs &l = wcs.linear;
    std::vector<Card> cards;
    cards.push_back(count_card("WCSAXES", 2, ""));
    cards.push_back(text_card("CTYPE1", sip ? "RA---TAN-SIP" : "RA---TAN",
        "tangent plane"));
    cards.push_back(text_card("CTYPE2", sip ? "DEC--TAN-SIP" : "DEC--TAN",
        sip ? "with SIP distortion" : ""));
    cards.push_back(text_card("CUNIT1", "deg", ""));
    cards.push_back(text_card("CUNIT2", "deg", ""));
    cards.push_back(text_card("RADESYS", "ICRS", ""));
    cards.push_back(number_card("CRVAL1", l.crval_ra,
        "RA of the reference pixel, deg"));
    cards.push_back(number_card("CRVAL2", l.crval_dec,
        "Dec of the reference pixel, deg"));
    cards.push_back(number_card("CRPIX1", l.crpix_x + 1.0,
        "reference pixel, counted from 1"));
    cards.push_back(number_card("CRPIX2", l.crpix_y + 1.0, ""));
    cards.push_back(number_card("CD1_1", l.cd11, "deg per pixel"));
    cards.push_back(number_card("CD1_2", l.cd12, ""));
    cards.push_back(number_card("CD2_1", l.cd21, ""));
    cards.push_back(number_card("CD2_2", l.cd22, ""));
    if (!sip) {
        return cards;
    }
    cards.push_back(count_card("A_ORDER", wcs.order,
        "distortion of x, in pixels"));
    for (int d = 2; d <= wcs.order; ++d) {
        for (int q = 0; q <= d; ++q) {
            cards.push_back(number_card(term_key("A", d - q, q),
                wcs.a[static_cast<std::size_t>(poly_index(d - q, q))], ""));
        }
    }
    cards.push_back(count_card("B_ORDER", wcs.order,
        "distortion of y, in pixels"));
    for (int d = 2; d <= wcs.order; ++d) {
        for (int q = 0; q <= d; ++q) {
            cards.push_back(number_card(term_key("B", d - q, q),
                wcs.b[static_cast<std::size_t>(poly_index(d - q, q))], ""));
        }
    }
    if (wcs.inverse_order < 1) {
        return cards;
    }
    cards.push_back(count_card("AP_ORDER", wcs.inverse_order,
        "the reverse, sky to pixel"));
    for (int d = 0; d <= wcs.inverse_order; ++d) {
        for (int q = 0; q <= d; ++q) {
            cards.push_back(number_card(term_key("AP", d - q, q),
                wcs.ap[static_cast<std::size_t>(poly_index(d - q, q))], ""));
        }
    }
    cards.push_back(count_card("BP_ORDER", wcs.inverse_order, ""));
    for (int d = 0; d <= wcs.inverse_order; ++d) {
        for (int q = 0; q <= d; ++q) {
            cards.push_back(number_card(term_key("BP", d - q, q),
                wcs.bp[static_cast<std::size_t>(poly_index(d - q, q))], ""));
        }
    }
    return cards;
}

// The projection's cards followed by the OBJ keywords of the solution.
std::vector<Card>
solution_cards(const Plate_solution &solution,
    const std::string &catalog_name, double epoch_year)
{
    std::vector<Card> cards = wcs_cards(solution.wcs);
    cards.push_back(text_card("OBJREFCA", catalog_name,
        "reference star catalog"));
    cards.push_back(number_card("OBJEPOCH", epoch_year,
        "star positions moved to this year"));
    cards.push_back(count_card("OBJNMAT", solution.stars_matched,
        "sources on a catalog star"));
    cards.push_back(count_card("OBJNFIT", solution.stars_used,
        "clean stars the solution was fitted to"));
    cards.push_back(count_card("OBJORDER", solution.order_used,
        "order of the distortion fitted; 1 is none"));
    cards.push_back(number_card("OBJRMSRA", solution.rms_ra,
        "scatter of the stars fitted in RA, arcsec"));
    cards.push_back(number_card("OBJRMSDE", solution.rms_dec,
        "the same in Dec"));
    cards.push_back(number_card("OBJUNEXP", solution.unexplained_arcsec,
        "scatter beyond the stars' own errors, arcsec"));
    cards.push_back(number_card("OBJSCALE", solution.scale_arcsec,
        "arcsec per pixel"));
    cards.push_back(number_card("OBJROT", solution.rotation_deg,
        "y axis, deg from north through east"));
    cards.push_back(flag_card("OBJMIRR", solution.mirrored,
        "east clockwise from north as stored"));
    return cards;
}

// True for a key in the list of projection and OBJ keywords, or a SIP
// term.
bool
is_solution_key(const std::string &key)
{
    static const char *k_keys[] = {"WCSAXES", "CTYPE1", "CTYPE2", "CUNIT1",
        "CUNIT2", "RADESYS", "RADECSYS", "CRVAL1", "CRVAL2", "CRPIX1",
        "CRPIX2", "CD1_1", "CD1_2", "CD2_1", "CD2_2", "CDELT1", "CDELT2",
        "CROTA1", "CROTA2", "PC1_1", "PC1_2", "PC2_1", "PC2_2", "LONPOLE",
        "LATPOLE", "A_ORDER", "B_ORDER", "AP_ORDER", "BP_ORDER", "A_DMAX",
        "B_DMAX", "OBJREFCA", "OBJEPOCH", "OBJNMAT", "OBJNFIT", "OBJORDER",
        "OBJRMSRA", "OBJRMSDE", "OBJUNEXP", "OBJSCALE", "OBJROT",
        "OBJMIRR"};
    for (const char *k : k_keys) {
        if (key == k) {
            return true;
        }
    }
    return is_term_key(key);
}

// Reads CRVAL, CRPIX and the CD matrix, then the SIP terms when CTYPE1
// says there are any. Nothing when a needed keyword is missing or not
// finite, or the SIP orders are missing, unequal or outside 2 to 5.
// Reverse terms are read only if their orders agree and are 1 to 6.
std::optional<Sky_wcs>
wcs_from_header(const Header &header)
{
    const auto ctype1 = header.text("CTYPE1");
    const auto ctype2 = header.text("CTYPE2");
    if (!ctype1 || !ctype2 || ctype1->compare(0, 8, "RA---TAN") != 0 ||
        ctype2->compare(0, 8, "DEC--TAN") != 0) {
        return std::nullopt;
    }
    const char *k_needed[] = {"CRVAL1", "CRVAL2", "CRPIX1", "CRPIX2",
        "CD1_1", "CD1_2", "CD2_1", "CD2_2"};
    double value[8];
    for (int i = 0; i < 8; ++i) {
        const auto number = header.number(k_needed[i]);
        if (!number || !std::isfinite(*number)) {
            return std::nullopt;
        }
        value[i] = *number;
    }
    Sky_wcs wcs;
    wcs.linear.crval_ra = value[0];
    wcs.linear.crval_dec = value[1];
    wcs.linear.crpix_x = value[2] - 1.0;
    wcs.linear.crpix_y = value[3] - 1.0;
    wcs.linear.cd11 = value[4];
    wcs.linear.cd12 = value[5];
    wcs.linear.cd21 = value[6];
    wcs.linear.cd22 = value[7];
    if (*ctype1 != "RA---TAN-SIP") {
        return wcs;
    }
    const auto a_order = header.number("A_ORDER");
    const auto b_order = header.number("B_ORDER");
    if (!a_order || !b_order || *a_order != *b_order || *a_order < 2.0 ||
        *a_order > k_sip_max_order) {
        return std::nullopt;
    }
    wcs.order = static_cast<int>(*a_order);
    for (int d = 2; d <= wcs.order; ++d) {
        for (int q = 0; q <= d; ++q) {
            const std::size_t k =
                static_cast<std::size_t>(poly_index(d - q, q));
            // A term a header leaves out is 0.
            wcs.a[k] = header.number(term_key("A", d - q, q)).value_or(0.0);
            wcs.b[k] = header.number(term_key("B", d - q, q)).value_or(0.0);
        }
    }
    const auto ap_order = header.number("AP_ORDER");
    const auto bp_order = header.number("BP_ORDER");
    if (ap_order && bp_order && *ap_order == *bp_order && *ap_order >= 1.0 &&
        *ap_order <= k_sip_max_inverse) {
        wcs.inverse_order = static_cast<int>(*ap_order);
        for (int d = 0; d <= wcs.inverse_order; ++d) {
            for (int q = 0; q <= d; ++q) {
                const std::size_t k =
                    static_cast<std::size_t>(poly_index(d - q, q));
                wcs.ap[k] =
                    header.number(term_key("AP", d - q, q)).value_or(0.0);
                wcs.bp[k] =
                    header.number(term_key("BP", d - q, q)).value_or(0.0);
            }
        }
    }
    return wcs;
}

}  // namespace objectica
