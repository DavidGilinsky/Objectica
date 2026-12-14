// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/fits_file_test.cpp
// Purpose:       Tests for read_fits and Header on files written for the
//                purpose: 16-bit camera frames, float masters, compressed
//                images, header-only reads, odd file names, and failures.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cstdio>
#include <stdexcept>
#include <string>

#include "fits_file.hpp"
#include "fits_fixture.hpp"
#include "test_util.hpp"

namespace {

using objectica::Fits_frame;

// Checks that pixel (x, y) of the frame holds base + 100 * y + x, as write_fits
// in the fixture writes it.
void
check_pixels(const Fits_frame &frame, double base, const std::string &tag)
{
    bool all = true;
    for (long y = 0; y < frame.image.height; ++y) {
        for (long x = 0; x < frame.image.width; ++x) {
            const float want = static_cast<float>(base + 100 * y + x);
            if (frame.image.at(x, y) != want) {
                all = false;
            }
        }
    }
    test::check(all, tag + ": every pixel has its expected value");
}

// A table with columns of words beside columns of numbers comes back as
// written: the words whole, an empty word empty, and the numbers exact.
void
test_table_with_words()
{
    using namespace objectica;
    Fits_table table;
    table.name = "KNOWN";
    Table_column names;
    names.name = "OBJECT";
    names.is_text = true;
    names.text = {"(1241)", "", "2014 HK714 with a long tail"};
    Table_column values;
    values.name = "RES_RA";
    values.unit = "arcsec";
    values.values = {0.125, -3.5, 1.0e-7};
    Table_column whole;
    whole.name = "ROW";
    whole.integer = true;
    whole.values = {7.0, -1.0, 123456.0};
    table.columns = {names, values, whole};
    const std::string path = "fits_file_test_words.fits";
    write_fits_table(path, Header(), {}, {}, table);
    Header primary;
    const Fits_table back = read_fits_table(path, "KNOWN", primary);
    std::remove(path.c_str());
    test::check_eq(back.columns.size(), std::size_t(3), "words: 3 columns");
    const Table_column *object = back.column("OBJECT");
    test::check(object != nullptr && object->is_text &&
        object->text == names.text && object->values.empty(),
        "words: the column of words comes back whole");
    test::check_eq(object != nullptr ? object->rows() : 0, std::size_t(3),
        "words: 3 rows");
    const Table_column *res = back.column("RES_RA");
    test::check(res != nullptr && !res->is_text && res->unit == "arcsec" &&
        res->values == values.values, "words: the numbers are exact");
    const Table_column *row = back.column("ROW");
    test::check(row != nullptr && row->integer &&
        row->values == whole.values, "words: the whole numbers too");
    // Columns of unequal length are refused, words or numbers.
    table.columns[0].text.pop_back();
    bool refused = false;
    try {
        write_fits_table(path, Header(), {}, {}, table);
    } catch (const std::runtime_error &) {
        refused = true;
    }
    std::remove(path.c_str());
    test::check(refused, "words: a short column of words is refused");
}

}  // namespace

// Holds read_fits to files the fixture writes (16-bit, header only, 32-bit
// float, tile-compressed, a name with brackets) and to the header's text and
// number readers, and to naming the path of a file it cannot read. Runs the
// table test first. Takes no arguments.
int
main()
{
    test_table_with_words();
    const std::vector<test::Fixture_card> cards = {
        test::text_card("IMAGETYP", "Light Frame"),
        test::text_card("OBJECT", "It's a test"),
        test::text_card("XBINTEXT", "1.0"),
        test::text_card("EMPTY", ""),
        test::number_card("EXPTIME", 120.0),
        test::number_card("FOCALLEN", 1295.0),
    };

    // A 16-bit camera frame. Values above 32767 prove BZERO is applied.
    const std::string plain = test::temp_path("plain.fits");
    test::write_fits(plain, 8, 6, USHORT_IMG, false, 40000.0, cards);
    {
        const Fits_frame frame = objectica::read_fits(plain, true);
        test::check_eq(frame.image.width, 8L, "width");
        test::check_eq(frame.image.height, 6L, "height");
        test::check_eq(frame.image.pixels.size(), std::size_t(48),
            "pixel count");
        check_pixels(frame, 40000.0, "16-bit");

        const objectica::Header &h = frame.header;
        test::check_eq(h.text("IMAGETYP").value_or("?"),
            std::string("Light Frame"), "string value is unquoted");
        test::check_eq(h.text("OBJECT").value_or("?"),
            std::string("It's a test"), "doubled quote is restored");
        test::check(h.find("IMAGETYP") != nullptr &&
            h.find("IMAGETYP")->is_string, "string card is marked");
        test::check(h.find("EXPTIME") != nullptr &&
            !h.find("EXPTIME")->is_string, "number card is not");
        test::check(h.number("EXPTIME").value_or(-1) == 120.0,
            "number value");
        test::check(h.number("XBINTEXT").value_or(-1) == 1.0,
            "a quoted number still reads as a number");
        test::check(!h.number("IMAGETYP").has_value(),
            "text does not read as a number");
        test::check(!h.text("EMPTY").has_value(),
            "an empty value reads as absent");
        test::check(h.has("EMPTY"), "but the card is there");
        test::check(!h.has("NOSUCH") && !h.text("NOSUCH").has_value() &&
            !h.number("NOSUCH").has_value(), "absent keyword");
        test::check(h.number("BITPIX").value_or(0) == 16.0,
            "structural cards are kept");
    }

    // Header only: the size is known, no pixels are held.
    {
        const Fits_frame frame = objectica::read_fits(plain, false);
        test::check_eq(frame.image.width, 8L, "header-only width");
        test::check(frame.image.pixels.empty(), "header-only has no pixels");
        test::check(frame.header.has("EXPTIME"), "header-only has cards");
    }

    // A 32-bit float master, as PixInsight writes.
    const std::string master = test::temp_path("master.fit");
    test::write_fits(master, 4, 4, FLOAT_IMG, false, 0.25, cards);
    {
        const Fits_frame frame = objectica::read_fits(master, true);
        check_pixels(frame, 0.25, "float");
        test::check(frame.header.number("BITPIX").value_or(0) == -32.0,
            "float BITPIX");
    }

    // A tile-compressed image lives in an extension, after an empty primary.
    const std::string packed = test::temp_path("packed.fits.fz");
    test::write_fits(packed, 8, 6, USHORT_IMG, true, 40000.0, cards);
    {
        const Fits_frame frame = objectica::read_fits(packed, true);
        test::check_eq(frame.image.width, 8L, "compressed width");
        check_pixels(frame, 40000.0, "compressed");
        test::check(frame.header.has("EXPTIME"), "compressed has cards");
    }

    // A name CFITSIO's ordinary open would misread as an instruction.
    const std::string odd = test::temp_path("odd[1]+name.fits");
    test::write_fits(odd, 4, 4, USHORT_IMG, false, 100.0, cards);
    {
        const Fits_frame frame = objectica::read_fits(odd, true);
        check_pixels(frame, 100.0, "bracketed name");
    }

    // Failures name the file.
    bool threw = false;
    try {
        objectica::read_fits("/no/such/dir/frame.fits", true);
    } catch (const std::runtime_error &e) {
        threw = std::string(e.what()).find("/no/such/dir/frame.fits") !=
            std::string::npos;
    }
    test::check(threw, "a missing file throws and names the path");

    const std::string junk = test::temp_path("junk.fits");
    {
        std::FILE *f = std::fopen(junk.c_str(), "w");
        std::fputs("this is not a FITS file\n", f);
        std::fclose(f);
    }
    threw = false;
    try {
        objectica::read_fits(junk, true);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a file that is not FITS throws");

    for (const std::string &p : {plain, master, packed, odd, junk}) {
        std::remove(p.c_str());
    }
    return test::test_result();
}
