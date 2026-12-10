// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/fits_file.hpp
// Purpose:       Reading a FITS frame through CFITSIO: every header card of
//                the first 2-dimensional image, and optionally its pixels as
//                32-bit floats.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <optional>
#include <string>
#include <vector>

namespace objectica {

struct Card {
    std::string key;
    std::string value;    // quotes removed from string values
    std::string comment;
    bool is_string = false;
};

// The header as written, in order. Nothing is dropped, so a keyword that no
// dialect maps is still there to be read.
class Header {
public:
    void add(Card card);
    const std::vector<Card> &cards() const;

    // First card with this keyword, or null.
    const Card *find(const std::string &key) const;
    bool has(const std::string &key) const;

    // The value as text, trimmed; nothing if absent or empty.
    std::optional<std::string> text(const std::string &key) const;

    // The value as a number, whether the card held a number or a quoted one
    // (PixInsight writes XBINNING as 1.0). Nothing if absent or not numeric.
    std::optional<double> number(const std::string &key) const;

private:
    std::vector<Card> cards_;
};

struct Image {
    long width = 0;
    long height = 0;
    // Row 0 is the first row stored in the file. Whether that is the top or
    // the bottom of the picture is the ROWORDER card's business.
    std::vector<float> pixels;

    float
    at(long x, long y) const
    {
        return pixels[static_cast<std::size_t>(y * width + x)];
    }
};

struct Fits_frame {
    Header header;
    Image image;    // width and height always set; pixels only if requested
};

// Reads the first HDU holding a 2-dimensional image (NAXIS3 = 1 is accepted),
// so a tile-compressed file works as well as a plain one. Integer pixels come
// back scaled by BZERO and BSCALE. Throws std::runtime_error naming the file
// and CFITSIO's reason.
Fits_frame read_fits(const std::string &path, bool with_pixels);

}  // namespace objectica
