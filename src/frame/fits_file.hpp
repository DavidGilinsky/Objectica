// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/fits_file.hpp
// Purpose:       Reading and writing FITS frames through CFITSIO: every
//                header card of the first 2-dimensional image, and
//                optionally its pixels as 32-bit floats. Also the types every
//                frame reader shares.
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
    // The card as it stood in a FITS file, 80 characters or fewer. Empty when
    // the card did not come from FITS. Used to copy a card unchanged.
    std::string raw;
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
    // Multiply a pixel by this to express it in 16-bit camera units (ADU).
    // 1 for a camera frame. PixInsight masters hold values from 0 to 1, for
    // which this is 65535.
    double adu_scale = 1.0;
};

// Reads the first HDU holding a 2-dimensional image (NAXIS3 = 1 is accepted),
// so a tile-compressed file works as well as a plain one. Integer pixels come
// back scaled by BZERO and BSCALE. Throws std::runtime_error naming the file
// and CFITSIO's reason.
Fits_frame read_fits(const std::string &path, bool with_pixels);

// True when FITS files may be read from several threads at once, which
// depends on how the CFITSIO library on this machine was built.
bool fits_reading_is_thread_safe();

// Reads a frame of either supported kind, chosen by the file name: ".xisf"
// is read as XISF, anything else as FITS.
Fits_frame read_frame(const std::string &path, bool with_pixels);

// Writes a 32-bit float FITS image. `copy_from` supplies the header: every
// card except those that describe the pixel layout is carried over as it
// was. `extra` cards are then added or replaced, and each `history` line is
// appended. An existing file is replaced. Throws std::runtime_error.
void write_fits_float(const std::string &path, const Image &image,
    const Header &copy_from, const std::vector<Card> &extra,
    const std::vector<std::string> &history);

}  // namespace objectica
