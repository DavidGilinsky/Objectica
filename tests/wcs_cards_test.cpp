// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          wcs_cards_test.cpp
// Purpose:       Tests of a plate solution as FITS header cards: what is
//                written, that it reads back the same, and that a file's
//                header is changed where it stands with nothing of an older
//                solution left.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cmath>
#include <cstdio>
#include <string>

#include "fits_file.hpp"
#include "projection.hpp"
#include "solve.hpp"
#include "synth_sky.hpp"
#include "test_util.hpp"
#include "wcs_cards.hpp"

using namespace objectica;

namespace {

constexpr int k_width = 640;
constexpr int k_height = 480;

// An invented solution for a frame of 640 by 480: 2.1 arcseconds a pixel,
// turned 123 degrees, with distortion that moves the corner 3.5 pixels and
// its reverse polynomials fitted.
Sky_wcs
invented_wcs()
{
    Sky_wcs wcs;
    wcs.linear = synth::make_wcs(211.25, -17.5, k_width, k_height, 2.1,
        123.0, false);
    synth::add_distortion(wcs, k_width, k_height, 3.5);
    fit_sip_reverse(wcs, k_width, k_height);
    return wcs;
}

// A header holding the cards given, in order.
Header
as_header(const std::vector<Card> &cards)
{
    Header header;
    for (const Card &card : cards) {
        header.add(card);
    }
    return header;
}

// The largest difference between where 2 solutions put the pixels of a
// grid over the frame, arcseconds.
double
largest_difference(const Sky_wcs &a, const Sky_wcs &b)
{
    double worst = 0.0;
    for (int j = 0; j <= 8; ++j) {
        for (int i = 0; i <= 8; ++i) {
            const double x = (k_width - 1.0) * i / 8.0;
            const double y = (k_height - 1.0) * j / 8.0;
            double ra_a = 0.0;
            double dec_a = 0.0;
            double ra_b = 0.0;
            double dec_b = 0.0;
            pixel_to_sky(a, x, y, ra_a, dec_a);
            pixel_to_sky(b, x, y, ra_b, dec_b);
            worst = std::max(worst, 3600.0 *
                angular_separation_deg(ra_a, dec_a, ra_b, dec_b));
        }
    }
    return worst;
}

// The cards of a distorted solution must name TAN-SIP and ICRS, count CRPIX
// from 1, hold the orders as whole numbers and only the terms that belong,
// and read back to the same solution. With no distortion there must be no
// SIP card at all.
void
test_cards()
{
    const Sky_wcs wcs = invented_wcs();
    const Header header = as_header(wcs_cards(wcs));
    test::check_eq(header.text("CTYPE1").value_or(""),
        std::string("RA---TAN-SIP"), "CTYPE1 names the distortion");
    test::check_eq(header.text("CTYPE2").value_or(""),
        std::string("DEC--TAN-SIP"), "CTYPE2");
    test::check_eq(header.text("RADESYS").value_or(""), std::string("ICRS"),
        "the frame of the star catalog");
    // FITS counts pixels from 1.
    test::check(header.number("CRPIX1").value_or(0.0) ==
        0.5 * (k_width - 1) + 1.0 && header.number("CRPIX2").value_or(0.0) ==
        0.5 * (k_height - 1) + 1.0, "CRPIX is 1 more than the pixel");
    test::check(header.find("A_ORDER") != nullptr &&
        header.find("A_ORDER")->value == "3" &&
        header.find("AP_ORDER")->value == "5" &&
        header.find("WCSAXES")->value == "2",
        "orders and axes are whole numbers");
    test::check(header.has("A_3_0") && header.has("B_0_3") &&
        header.has("A_2_0") && !header.has("A_1_0") && !header.has("A_4_0"),
        "distortion terms of orders 2 and 3 only");
    test::check(header.has("AP_0_0") && header.has("BP_5_0") &&
        !header.has("AP_6_0"), "reverse terms of orders 0 to 5");

    const auto back = wcs_from_header(header);
    test::check(back.has_value(), "the cards read back");
    if (back) {
        test::check(back->order == 3 && back->inverse_order == 5,
            "with the same orders");
        test::check(largest_difference(wcs, *back) < 1.0e-8,
            "and put every pixel in the same place, got " +
            std::to_string(largest_difference(wcs, *back)));
        test::check(std::fabs(back->ap[4] - wcs.ap[4]) <=
            1.0e-12 * std::fabs(wcs.ap[4]), "reverse terms come back");
    }

    // No distortion: the plain projection, with no SIP keyword at all.
    Sky_wcs flat;
    flat.linear = wcs.linear;
    const Header plain = as_header(wcs_cards(flat));
    test::check_eq(plain.text("CTYPE1").value_or(""),
        std::string("RA---TAN"), "no distortion: CTYPE1");
    test::check(!plain.has("A_ORDER") && !plain.has("AP_ORDER"),
        "no distortion: no SIP cards");
    const auto flat_back = wcs_from_header(plain);
    test::check(flat_back && flat_back->order == 0 &&
        largest_difference(flat, *flat_back) < 1.0e-8,
        "no distortion: reads back");
}

// No solution may be read from an empty header, from the older CDELT and
// CROTA form, from another projection, or from SIP cards without their
// order.
void
test_not_read()
{
    test::check(!wcs_from_header(Header()), "an empty header holds none");
    // A solution in the older CDELT and CROTA form is not guessed at.
    Header old;
    Card card;
    card.key = "CTYPE1";
    card.value = "RA---TAN";
    card.is_string = true;
    old.add(card);
    card.key = "CTYPE2";
    card.value = "DEC--TAN";
    old.add(card);
    card.is_string = false;
    for (const char *key : {"CRVAL1", "CRVAL2", "CRPIX1", "CRPIX2", "CDELT1",
            "CDELT2", "CROTA2"}) {
        card.key = key;
        card.value = "1.5";
        old.add(card);
    }
    test::check(!wcs_from_header(old), "no CD matrix: not read");

    // Another projection.
    Header other = as_header(wcs_cards(invented_wcs()));
    Header changed;
    for (Card c : other.cards()) {
        if (c.key == "CTYPE1") {
            c.value = "RA---ZEA";
        }
        changed.add(c);
    }
    test::check(!wcs_from_header(changed), "another projection: not read");

    // SIP named but its order missing.
    Header broken;
    for (const Card &c : other.cards()) {
        if (c.key != "A_ORDER") {
            broken.add(c);
        }
    }
    test::check(!wcs_from_header(broken), "SIP without its order: not read");
}

// is_solution_key must know the keywords of a solution in every form, and
// leave alone keywords that only resemble them.
void
test_keys()
{
    for (const char *key : {"CRVAL1", "CD2_1", "CDELT1", "CROTA2", "PC1_2",
            "A_ORDER", "A_2_0", "B_0_3", "AP_0_0", "BP_5_1", "RADESYS",
            "OBJNFIT", "OBJUNEXP", "WCSAXES"}) {
        test::check(is_solution_key(key),
            std::string(key) + " belongs to a solution");
    }
    for (const char *key : {"DATE-OBS", "RA", "DEC", "OBJCTRA", "EXPTIME",
            "A_", "AP", "B_ORDERS", "A_2_", "A_x_0", "OBJWIDTH", "OBJPSF",
            "SATURATE", "EQUINOX", "AIRMASS", "BAYERPAT"}) {
        test::check(!is_solution_key(key),
            std::string(key) + " does not");
    }
}

// The cards of a whole solution must hold the catalog, the epoch, the star
// counts, the order and the orientation with the projection among them,
// every one a keyword of 8 characters at most that is_solution_key knows.
void
test_solution_cards()
{
    Plate_solution solution;
    solution.solved = true;
    solution.wcs = invented_wcs();
    solution.stars_matched = 812;
    solution.stars_used = 640;
    solution.order_used = 3;
    solution.rms_ra = 0.21;
    solution.rms_dec = 0.19;
    solution.unexplained_arcsec = 0.05;
    solution.scale_arcsec = 2.1;
    solution.rotation_deg = 123.0;
    const Header header =
        as_header(solution_cards(solution, "Gaia3", 2026.5));
    test::check_eq(header.text("OBJREFCA").value_or(""),
        std::string("Gaia3"), "the catalog by its MPC name");
    test::check(header.number("OBJEPOCH").value_or(0.0) == 2026.5,
        "the date of the star positions");
    test::check(header.find("OBJNMAT")->value == "812" &&
        header.find("OBJNFIT")->value == "640" &&
        header.find("OBJORDER")->value == "3", "star counts and order");
    test::check(header.find("OBJMIRR")->value == "F", "not mirrored");
    test::check(wcs_from_header(header).has_value(),
        "the projection is among them");
    for (const Card &card : header.cards()) {
        test::check(is_solution_key(card.key),
            card.key + " is removed with the solution it belongs to");
        test::check(card.key.size() <= 8, card.key + " fits a FITS keyword");
    }
}

// A frame that already carries a solution of another form, and of a higher
// order, gets the new one and keeps nothing of the old; its other cards
// and its pixels are untouched.
void
test_update_file()
{
    const std::string path = "wcs_cards_test_frame.fits";
    Image image;
    image.width = 8;
    image.height = 6;
    image.pixels.resize(48);
    for (std::size_t i = 0; i < image.pixels.size(); ++i) {
        image.pixels[i] = 100.0f + static_cast<float>(i);
    }
    std::vector<Card> before;
    Card card;
    card.key = "DATE-OBS";
    card.value = "2026-03-04T05:06:07.890";
    card.is_string = true;
    before.push_back(card);
    card.is_string = false;
    for (const char *key : {"CDELT1", "CDELT2", "CROTA2", "A_5_0", "BP_6_0",
            "CRVAL1", "OBJNFIT", "EXPTIME"}) {
        card.key = key;
        card.value = "7.25";
        before.push_back(card);
    }
    write_fits_float(path, image, Header(), before, {"taken long ago"});

    const Sky_wcs wcs = invented_wcs();
    update_fits_header(path, is_solution_key, wcs_cards(wcs),
        {"solved today"});
    const Fits_frame after = read_fits(path, true);
    test::check(!after.header.has("CDELT1") && !after.header.has("CROTA2") &&
        !after.header.has("A_5_0") && !after.header.has("BP_6_0") &&
        !after.header.has("OBJNFIT"), "nothing of the old solution is left");
    test::check(after.header.number("EXPTIME").value_or(0.0) == 7.25 &&
        after.header.text("DATE-OBS").value_or("") ==
        "2026-03-04T05:06:07.890", "the other cards are kept");
    test::check(after.header.number("CRVAL1").value_or(0.0) ==
        wcs.linear.crval_ra, "a card of the same name is replaced");
    const Card *order = after.header.find("A_ORDER");
    test::check(order != nullptr && order->value == "3",
        "the order is stored as a whole number, got '" +
        (order != nullptr ? order->value : std::string("nothing")) + "'");
    const auto back = wcs_from_header(after.header);
    test::check(back && largest_difference(wcs, *back) < 1.0e-7,
        "the solution reads back from the file");
    bool same = after.image.pixels.size() == image.pixels.size();
    for (std::size_t i = 0; same && i < image.pixels.size(); ++i) {
        same = after.image.pixels[i] == image.pixels[i];
    }
    test::check(same, "the pixels are untouched");
    int old_history = 0;
    int new_history = 0;
    for (const Card &c : after.header.cards()) {
        if (c.key == "HISTORY") {
            old_history += c.comment.find("taken long ago") !=
                std::string::npos || c.value.find("taken long ago") !=
                std::string::npos;
            new_history += c.comment.find("solved today") !=
                std::string::npos || c.value.find("solved today") !=
                std::string::npos;
        }
    }
    test::check(old_history == 1 && new_history == 1,
        "history is added to, not replaced");

    // A second solution over the first, without distortion.
    Sky_wcs flat;
    flat.linear = wcs.linear;
    update_fits_header(path, is_solution_key, wcs_cards(flat), {});
    const Fits_frame again = read_fits(path, false);
    test::check(!again.header.has("A_ORDER") && !again.header.has("A_3_0") &&
        again.header.text("CTYPE1").value_or("") == "RA---TAN",
        "a later solution without distortion leaves no SIP card");
    std::remove(path.c_str());

    bool threw = false;
    try {
        update_fits_header("/no/such/frame.fits", is_solution_key, {}, {});
    } catch (const std::exception &) {
        threw = true;
    }
    test::check(threw, "a file that is not there is an error");
}

}  // namespace

// Runs the tests of a plate solution as header cards: writing, reading back,
// the keywords, a whole solution's cards, and updating a file.
int
main()
{
    test_cards();
    test_not_read();
    test_keys();
    test_solution_cards();
    test_update_file();
    return test::test_result();
}
