// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/fits_fixture.hpp
// Purpose:       Writes small FITS files for tests, so no test depends on
//                real frames. Values are invented; no real site appears.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <cstdio>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <vector>

#include <fitsio.h>

namespace test {

struct Fixture_card {
    enum class Kind { Text, Number, Logical };

    std::string key;
    Kind kind;
    std::string text;
    double number = 0.0;
};

// A card with a text value.
inline Fixture_card
text_card(const std::string &key, const std::string &value)
{
    return {key, Fixture_card::Kind::Text, value, 0.0};
}

// A card with a numeric value.
inline Fixture_card
number_card(const std::string &key, double value)
{
    return {key, Fixture_card::Kind::Number, "", value};
}

// A path in the system temporary directory that is unique to this process.
inline std::string
temp_path(const std::string &name)
{
    const char *dir = std::getenv("TMPDIR");
    return std::string(dir != nullptr ? dir : "/tmp") + "/objectica_test_" +
        std::to_string(static_cast<long>(getpid())) + "_" + name;
}

// Writes an image whose pixel (x, y) holds base + 100 * y + x.
//   bitpix   USHORT_IMG for a camera frame, FLOAT_IMG for a master
//   compress true to write a tile-compressed image in an extension; needs
//            bitpix USHORT_IMG
inline void
write_fits(const std::string &path, long width, long height, int bitpix,
    bool compress, double base, const std::vector<Fixture_card> &cards)
{
    std::remove(path.c_str());
    int status = 0;
    fitsfile *f = nullptr;
    fits_create_diskfile(&f, path.c_str(), &status);
    if (compress) {
        fits_set_compression_type(f, RICE_1, &status);
    }
    long naxes[2] = {width, height};
    fits_create_img(f, bitpix, 2, naxes, &status);
    for (const Fixture_card &c : cards) {
        if (c.kind == Fixture_card::Kind::Text) {
            fits_update_key_str(f, c.key.c_str(), c.text.c_str(), nullptr,
                &status);
        } else {
            double v = c.number;
            fits_update_key(f, TDOUBLE, c.key.c_str(), &v, nullptr, &status);
        }
    }
    std::vector<float> pixels;
    for (long y = 0; y < height; ++y) {
        for (long x = 0; x < width; ++x) {
            pixels.push_back(static_cast<float>(base + 100 * y + x));
        }
    }
    long first[2] = {1, 1};
    if (compress) {
        // CFITSIO will not convert types when writing a compressed image, so
        // the buffer must already be the image's own type.
        std::vector<unsigned short> raw(pixels.begin(), pixels.end());
        fits_write_pix(f, TUSHORT, first, width * height, raw.data(),
            &status);
    } else {
        fits_write_pix(f, TFLOAT, first, width * height, pixels.data(),
            &status);
    }
    fits_close_file(f, &status);
    if (status != 0) {
        char reason[FLEN_STATUS];
        fits_get_errstatus(status, reason);
        throw std::runtime_error("fixture " + path + ": " + reason);
    }
}

}  // namespace test
