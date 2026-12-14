// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/fits_file.hpp
// Purpose:       Reading and writing FITS frames through CFITSIO: every
//                header card of the first 2-dimensional image, and
//                optionally its pixels as 32-bit floats. Also the types every
//                frame reader shares.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <functional>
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
    // Appends a card. Nothing is replaced, so a keyword may appear twice.
    void add(Card card);
    // Every card, in the order added.
    const std::vector<Card> &cards() const;

    // First card with this keyword, or null.
    const Card *find(const std::string &key) const;
    // True if a card with this keyword is present, whatever its value.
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

    // The pixel at column x of stored row y, both counted from 0. The range is
    // not checked.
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

// Something that hands out an image a few rows at a time, so that many
// frames can be combined without holding any of them whole.
class Row_source {
public:
    virtual ~Row_source() = default;
    // Width of the image in pixels.
    virtual long width() const = 0;
    // Height of the image in rows.
    virtual long height() const = 0;
    // Copies rows [first_row, first_row + count) into `out`, which must hold
    // count * width() floats. Values are as stored, scaled by BZERO and
    // BSCALE for integer files.
    virtual void read_rows(long first_row, long count, float *out) = 0;
};

// A FITS image kept open for reading by rows. One object must not be used
// from 2 threads at once; separate objects may be, when
// fits_reading_is_thread_safe() is true.
class Fits_rows : public Row_source {
public:
    // Opens the first 2-dimensional image, as read_fits does. Throws
    // std::runtime_error.
    explicit Fits_rows(const std::string &path);
    // Closes the file.
    ~Fits_rows() override;
    Fits_rows(const Fits_rows &) = delete;
    Fits_rows &operator=(const Fits_rows &) = delete;

    // Width of the image in pixels.
    long width() const override;
    // Height of the image in rows.
    long height() const override;
    // Reads rows as Row_source::read_rows describes. Throws std::runtime_error
    // if the rows fall outside the image or CFITSIO fails.
    void read_rows(long first_row, long count, float *out) override;
    // The header of the image, read when the file was opened.
    const Header &header() const;
    // The file name the object was opened with.
    const std::string &path() const;

private:
    std::string path_;
    void *file_ = nullptr;    // a CFITSIO fitsfile; kept out of this header
    long width_ = 0;
    long height_ = 0;
    Header header_;
};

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

// Writes an 8-bit FITS image, one byte per pixel, with the given cards and
// history lines. Used for pixel maps. An existing file is replaced. Throws
// std::runtime_error.
void write_fits_bytes(const std::string &path, long width, long height,
    const std::vector<unsigned char> &bytes, const std::vector<Card> &cards,
    const std::vector<std::string> &history);

// One column of a table: a name, a unit, and a number per row. Whole-number
// columns are stored as 32-bit integers, the rest as doubles. A column of
// words has `is_text` set and its rows in `text`, with `values` left
// empty; it is stored as characters, as wide as its longest row. Spaces
// at the end of a word are not kept: FITS pads with them.
struct Table_column {
    std::string name;
    std::string unit;
    bool integer = false;
    std::vector<double> values;
    bool is_text = false;
    std::vector<std::string> text;

    // Number of rows: of `text` for a column of words, of `values` otherwise.
    std::size_t
    rows() const
    {
        return is_text ? text.size() : values.size();
    }
};

struct Fits_table {
    std::string name;    // EXTNAME
    std::vector<Table_column> columns;

    // The column of this name, or null.
    const Table_column *
    column(const std::string &wanted) const
    {
        for (const Table_column &c : columns) {
            if (c.name == wanted) {
                return &c;
            }
        }
        return nullptr;
    }
};

// Writes a FITS file holding one binary table. Its primary header carries
// the cards of `copy_from` (less those describing pixel storage), then
// `extra`, then the history lines. An existing file is replaced. Throws
// std::runtime_error.
void write_fits_table(const std::string &path, const Header &copy_from,
    const std::vector<Card> &extra, const std::vector<std::string> &history,
    const Fits_table &table);

// Reads the binary table of the given name and the file's primary header.
// Throws std::runtime_error.
Fits_table read_fits_table(const std::string &path, const std::string &name,
    Header &primary);

// Changes the primary header of a file where it stands, leaving the data
// alone: every card whose keyword `remove` answers true for is deleted,
// then `cards` are set (replacing any of the same keyword) and the
// history lines added. Throws std::runtime_error.
void update_fits_header(const std::string &path,
    const std::function<bool(const std::string &)> &remove,
    const std::vector<Card> &cards, const std::vector<std::string> &history);

}  // namespace objectica
