// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/fits_file.cpp
// Purpose:       Implementation of Header, read_fits and write_fits_float
//                over CFITSIO, and the reader dispatch by file name.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "fits_file.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

#include <fitsio.h>

#include "xisf_file.hpp"

namespace objectica {

namespace {

// The text without the spaces and tabs at either end.
std::string
trim(const std::string &s)
{
    std::size_t b = 0;
    std::size_t e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t')) {
        ++b;
    }
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t')) {
        --e;
    }
    return s.substr(b, e - b);
}

// CFITSIO hands back a string value with its quotes and with '' for a quote.
std::string
unquote(const std::string &raw)
{
    std::string out;
    for (std::size_t i = 1; i + 1 < raw.size(); ++i) {
        if (raw[i] == '\'' && i + 2 < raw.size() && raw[i + 1] == '\'') {
            ++i;
        }
        out.push_back(raw[i]);
    }
    return trim(out);
}

// Throws std::runtime_error of the path and CFITSIO's words for `status`.
[[noreturn]] void
fail(const std::string &path, int status)
{
    char reason[FLEN_STATUS];
    fits_get_errstatus(status, reason);
    throw std::runtime_error(path + ": " + reason);
}

// Closes the file on every path out of read_fits.
struct File_guard {
    fitsfile *file = nullptr;

    // Closes the file if one is held.
    ~File_guard()
    {
        if (file != nullptr) {
            int status = 0;
            fits_close_file(file, &status);
        }
    }
};

}  // namespace

// Appends a card.
void
Header::add(Card card)
{
    cards_.push_back(std::move(card));
}

// Every card, in the order added.
const std::vector<Card> &
Header::cards() const
{
    return cards_;
}

// The first card whose keyword is `key`, or null.
const Card *
Header::find(const std::string &key) const
{
    for (const Card &c : cards_) {
        if (c.key == key) {
            return &c;
        }
    }
    return nullptr;
}

// True when a card with this keyword is present.
bool
Header::has(const std::string &key) const
{
    return find(key) != nullptr;
}

// The card's value as text; nothing if the card is absent or its value empty.
std::optional<std::string>
Header::text(const std::string &key) const
{
    const Card *c = find(key);
    if (c == nullptr || c->value.empty()) {
        return std::nullopt;
    }
    return c->value;
}

// The card's value as a number; nothing if absent, empty or not a number
// through to its end.
std::optional<double>
Header::number(const std::string &key) const
{
    const Card *c = find(key);
    if (c == nullptr || c->value.empty()) {
        return std::nullopt;
    }
    char *end = nullptr;
    const double v = std::strtod(c->value.c_str(), &end);
    if (end != c->value.c_str() + c->value.size()) {
        return std::nullopt;
    }
    return v;
}

namespace {

// Reads every card of the header the file is positioned at.
void
read_cards(const std::string &path, fitsfile *f, Header &header)
{
    int status = 0;
    int card_count = 0;
    if (fits_get_hdrspace(f, &card_count, nullptr, &status)) {
        fail(path, status);
    }
    for (int i = 1; i <= card_count; ++i) {
        char key[FLEN_KEYWORD];
        char value[FLEN_VALUE];
        char comment[FLEN_COMMENT];
        char record[FLEN_CARD];
        if (fits_read_keyn(f, i, key, value, comment, &status) ||
            fits_read_record(f, i, record, &status)) {
            fail(path, status);
        }
        Card card;
        card.key = key;
        card.raw = record;
        card.comment = trim(comment);
        const std::string raw = trim(value);
        if (!raw.empty() && raw[0] == '\'') {
            card.is_string = true;
            card.value = unquote(raw);
        } else {
            card.value = raw;
        }
        header.add(std::move(card));
    }
}

// Opens `path`, moves to its first 2-dimensional image and reads its header.
// On return guard.file is open at that image.
void
open_image(const std::string &path, File_guard &guard, long &width,
    long &height, Header &header)
{
    int status = 0;
    // The "diskfile" form takes the name literally; the ordinary open would
    // read brackets and plus signs in a file name as instructions.
    if (fits_open_diskfile(&guard.file, path.c_str(), READONLY, &status)) {
        fail(path, status);
    }
    fitsfile *f = guard.file;

    int hdu_count = 0;
    if (fits_get_num_hdus(f, &hdu_count, &status)) {
        fail(path, status);
    }
    int naxis = 0;
    long naxes[3] = {0, 0, 1};
    bool found = false;
    for (int hdu = 1; hdu <= hdu_count && !found; ++hdu) {
        int type = 0;
        if (fits_movabs_hdu(f, hdu, &type, &status)) {
            fail(path, status);
        }
        if (type != IMAGE_HDU) {
            continue;
        }
        if (fits_get_img_dim(f, &naxis, &status)) {
            fail(path, status);
        }
        if (naxis != 2 && naxis != 3) {
            continue;
        }
        naxes[2] = 1;
        if (fits_get_img_size(f, 3, naxes, &status)) {
            fail(path, status);
        }
        found = naxes[0] > 0 && naxes[1] > 0 && naxes[2] == 1;
    }
    if (!found) {
        throw std::runtime_error(path + ": no 2-dimensional image found");
    }

    read_cards(path, f, header);
    width = naxes[0];
    height = naxes[1];
}

// Reads `count` rows starting at `first_row` (from 0) as floats into `out`,
// which must hold width * count values. Throws std::runtime_error with
// CFITSIO's reason.
void
read_image_rows(const std::string &path, fitsfile *f, long width,
    long first_row, long count, float *out)
{
    int status = 0;
    long first[3] = {1, first_row + 1, 1};
    int any_null = 0;
    if (fits_read_pix(f, TFLOAT, first,
        static_cast<long long>(width) * count, nullptr, out, &any_null,
        &status)) {
        fail(path, status);
    }
}

}  // namespace

// Reads the header of the first 2-dimensional image and, when `with_pixels` is
// true, its pixels as floats.
Fits_frame
read_fits(const std::string &path, bool with_pixels)
{
    File_guard guard;
    Fits_frame frame;
    open_image(path, guard, frame.image.width, frame.image.height,
        frame.header);
    if (with_pixels) {
        frame.image.pixels.resize(static_cast<std::size_t>(
            frame.image.width * frame.image.height));
        read_image_rows(path, guard.file, frame.image.width, 0,
            frame.image.height, frame.image.pixels.data());
    }
    return frame;
}

// Opens the file at its first 2-dimensional image, reads the header and keeps
// the file open.
Fits_rows::Fits_rows(const std::string &path) : path_(path)
{
    File_guard guard;
    open_image(path, guard, width_, height_, header_);
    file_ = guard.file;
    guard.file = nullptr;
}

// Closes the file.
Fits_rows::~Fits_rows()
{
    if (file_ != nullptr) {
        int status = 0;
        fits_close_file(static_cast<fitsfile *>(file_), &status);
    }
}

// Width of the image in pixels.
long
Fits_rows::width() const
{
    return width_;
}

// Height of the image in rows.
long
Fits_rows::height() const
{
    return height_;
}

// Reads rows [first_row, first_row + count) into `out`. Throws
// std::runtime_error if the rows fall outside the image.
void
Fits_rows::read_rows(long first_row, long count, float *out)
{
    if (first_row < 0 || count < 0 || first_row + count > height_) {
        throw std::runtime_error(path_ + ": rows requested outside the "
            "image");
    }
    read_image_rows(path_, static_cast<fitsfile *>(file_), width_, first_row,
        count, out);
}

// The image's header, read when the file was opened.
const Header &
Fits_rows::header() const
{
    return header_;
}

// The file name the object was opened with.
const std::string &
Fits_rows::path() const
{
    return path_;
}

// True when CFITSIO says it was built reentrant.
bool
fits_reading_is_thread_safe()
{
    return fits_is_reentrant() != 0;
}

// Reads the file as XISF when its name ends ".xisf" (in lower case), as FITS
// otherwise.
Fits_frame
read_frame(const std::string &path, bool with_pixels)
{
    const std::string ext = ".xisf";
    if (path.size() >= ext.size() &&
        path.compare(path.size() - ext.size(), ext.size(), ext) == 0) {
        return read_xisf(path, with_pixels);
    }
    return read_fits(path, with_pixels);
}

namespace {

// Cards that describe how the pixels are stored. The writer makes its own.
bool
is_structural(const std::string &key)
{
    static const char *k_keys[] = {"SIMPLE", "BITPIX", "NAXIS", "NAXIS1",
        "NAXIS2", "NAXIS3", "EXTEND", "BZERO", "BSCALE", "PCOUNT", "GCOUNT",
        "XTENSION", "END"};
    for (const char *k : k_keys) {
        if (key == k) {
            return true;
        }
    }
    return false;
}

// Writes one card to the header the file is positioned at. A card with `raw`
// text goes out as it stood. HISTORY, COMMENT and keyless cards write their
// comment text. Any other is set by keyword, replacing a card of the same
// keyword: as a string, a whole number (digits and signs only), a double, or a
// logical that is true for "T" alone. A CFITSIO error is left in `status`.
void
write_card(fitsfile *f, const Card &card, int *status)
{
    if (!card.raw.empty()) {
        fits_write_record(f, card.raw.c_str(), status);
        return;
    }
    const char *comment = card.comment.empty() ? nullptr :
        card.comment.c_str();
    if (card.key == "HISTORY") {
        fits_write_history(f, card.comment.c_str(), status);
    } else if (card.key == "COMMENT" || card.key.empty()) {
        fits_write_comment(f, card.comment.c_str(), status);
    } else if (card.is_string) {
        fits_update_key_str(f, card.key.c_str(), card.value.c_str(), comment,
            status);
    } else {
        char *end = nullptr;
        double v = std::strtod(card.value.c_str(), &end);
        const bool whole = !card.value.empty() &&
            card.value.find_first_not_of("+-0123456789") ==
            std::string::npos && card.value.size() < 16;
        if (whole && end == card.value.c_str() + card.value.size()) {
            // A count stays a count: other software reads the order of a
            // polynomial or a number of axes as an integer.
            LONGLONG n = std::strtoll(card.value.c_str(), nullptr, 10);
            fits_update_key(f, TLONGLONG, card.key.c_str(), &n, comment,
                status);
        } else if (!card.value.empty() &&
            end == card.value.c_str() + card.value.size()) {
            fits_update_key(f, TDOUBLE, card.key.c_str(), &v, comment,
                status);
        } else {
            int flag = card.value == "T";
            fits_update_key(f, TLOGICAL, card.key.c_str(), &flag, comment,
                status);
        }
    }
}

}  // namespace

// Writes the image as 32-bit floats with the cards of `copy_from` (less those
// of the pixel layout), then `extra`, then the history lines. A file already
// at `path` is removed first.
void
write_fits_float(const std::string &path, const Image &image,
    const Header &copy_from, const std::vector<Card> &extra,
    const std::vector<std::string> &history)
{
    std::remove(path.c_str());
    int status = 0;
    File_guard guard;
    if (fits_create_diskfile(&guard.file, path.c_str(), &status)) {
        fail(path, status);
    }
    fitsfile *f = guard.file;
    long naxes[2] = {image.width, image.height};
    fits_create_img(f, FLOAT_IMG, 2, naxes, &status);
    for (const Card &card : copy_from.cards()) {
        if (!is_structural(card.key)) {
            write_card(f, card, &status);
        }
    }
    for (Card card : extra) {
        card.raw.clear();
        write_card(f, card, &status);
    }
    for (const std::string &line : history) {
        fits_write_history(f, line.c_str(), &status);
    }
    long first[2] = {1, 1};
    // CFITSIO takes a non-const buffer but does not change it.
    fits_write_pix(f, TFLOAT, first,
        static_cast<long long>(image.width) * image.height,
        const_cast<float *>(image.pixels.data()), &status);
    if (status != 0) {
        fail(path, status);
    }
    fitsfile *closing = guard.file;
    guard.file = nullptr;
    if (fits_close_file(closing, &status)) {
        fail(path, status);
    }
}

// Writes an 8-bit image with the cards and history lines, removing a file
// already at `path`. Throws std::runtime_error if `bytes` does not hold width
// * height values.
void
write_fits_bytes(const std::string &path, long width, long height,
    const std::vector<unsigned char> &bytes, const std::vector<Card> &cards,
    const std::vector<std::string> &history)
{
    if (bytes.size() != static_cast<std::size_t>(width * height)) {
        throw std::runtime_error(path +
            ": byte count does not match the image size");
    }
    std::remove(path.c_str());
    int status = 0;
    File_guard guard;
    if (fits_create_diskfile(&guard.file, path.c_str(), &status)) {
        fail(path, status);
    }
    fitsfile *f = guard.file;
    long naxes[2] = {width, height};
    fits_create_img(f, BYTE_IMG, 2, naxes, &status);
    for (Card card : cards) {
        card.raw.clear();
        write_card(f, card, &status);
    }
    for (const std::string &line : history) {
        fits_write_history(f, line.c_str(), &status);
    }
    long first[2] = {1, 1};
    fits_write_pix(f, TBYTE, first, static_cast<long long>(width) * height,
        const_cast<unsigned char *>(bytes.data()), &status);
    if (status != 0) {
        fail(path, status);
    }
    fitsfile *closing = guard.file;
    guard.file = nullptr;
    if (fits_close_file(closing, &status)) {
        fail(path, status);
    }
}

// Writes an empty primary image carrying the cards, then 1 binary table:
// columns of words as characters, integer columns as 32-bit integers (values
// rounded), the rest as doubles. Throws std::runtime_error if the columns
// differ in their number of rows.
void
write_fits_table(const std::string &path, const Header &copy_from,
    const std::vector<Card> &extra, const std::vector<std::string> &history,
    const Fits_table &table)
{
    const std::size_t rows =
        table.columns.empty() ? 0 : table.columns.front().rows();
    for (const Table_column &column : table.columns) {
        if (column.rows() != rows) {
            throw std::runtime_error(path + ": table column '" +
                column.name + "' has a different number of rows");
        }
    }
    std::remove(path.c_str());
    int status = 0;
    File_guard guard;
    if (fits_create_diskfile(&guard.file, path.c_str(), &status)) {
        fail(path, status);
    }
    fitsfile *f = guard.file;
    // An empty primary image carrying the frame's own cards, so the table
    // file says by itself when and where its frame was taken.
    fits_create_img(f, BYTE_IMG, 0, nullptr, &status);
    for (const Card &card : copy_from.cards()) {
        if (!is_structural(card.key)) {
            write_card(f, card, &status);
        }
    }
    for (Card card : extra) {
        card.raw.clear();
        write_card(f, card, &status);
    }
    for (const std::string &line : history) {
        fits_write_history(f, line.c_str(), &status);
    }

    const int count = static_cast<int>(table.columns.size());
    std::vector<char *> names;
    std::vector<char *> forms;
    std::vector<char *> units;
    char form_double[] = "D";
    char form_int[] = "J";
    // A column of words is as wide as its longest row, and never empty.
    std::vector<std::string> text_forms(table.columns.size());
    for (std::size_t c = 0; c < table.columns.size(); ++c) {
        const Table_column &column = table.columns[c];
        names.push_back(const_cast<char *>(column.name.c_str()));
        if (column.is_text) {
            std::size_t widest = 1;
            for (const std::string &word : column.text) {
                widest = std::max(widest, word.size());
            }
            text_forms[c] = std::to_string(widest) + "A";
            forms.push_back(const_cast<char *>(text_forms[c].c_str()));
        } else {
            forms.push_back(column.integer ? form_int : form_double);
        }
        units.push_back(const_cast<char *>(column.unit.c_str()));
    }
    fits_create_tbl(f, BINARY_TBL, static_cast<LONGLONG>(rows), count,
        names.data(), forms.data(), units.data(), table.name.c_str(),
        &status);
    for (int c = 0; c < count && rows > 0; ++c) {
        const Table_column &column =
            table.columns[static_cast<std::size_t>(c)];
        if (column.is_text) {
            std::vector<char *> words(rows);
            for (std::size_t r = 0; r < rows; ++r) {
                words[r] = const_cast<char *>(column.text[r].c_str());
            }
            fits_write_col(f, TSTRING, c + 1, 1, 1,
                static_cast<LONGLONG>(rows), words.data(), &status);
        } else if (column.integer) {
            std::vector<long> whole(rows);
            for (std::size_t r = 0; r < rows; ++r) {
                whole[r] = std::lround(column.values[r]);
            }
            fits_write_col(f, TLONG, c + 1, 1, 1,
                static_cast<LONGLONG>(rows), whole.data(), &status);
        } else {
            fits_write_col(f, TDOUBLE, c + 1, 1, 1,
                static_cast<LONGLONG>(rows),
                const_cast<double *>(column.values.data()), &status);
        }
    }
    if (status != 0) {
        fail(path, status);
    }
    fitsfile *closing = guard.file;
    guard.file = nullptr;
    if (fits_close_file(closing, &status)) {
        fail(path, status);
    }
}

// Adds the cards of the first header to `primary`, then reads every column of
// the binary table `name`: columns of words without their trailing spaces, the
// rest as doubles, marked integer when the file stores them so. Throws
// std::runtime_error if the file has no table of that name.
Fits_table
read_fits_table(const std::string &path, const std::string &name,
    Header &primary)
{
    int status = 0;
    File_guard guard;
    if (fits_open_diskfile(&guard.file, path.c_str(), READONLY, &status)) {
        fail(path, status);
    }
    fitsfile *f = guard.file;
    read_cards(path, f, primary);
    if (fits_movnam_hdu(f, BINARY_TBL, const_cast<char *>(name.c_str()), 0,
        &status)) {
        throw std::runtime_error(path + ": no table named '" + name + "'");
    }
    long rows = 0;
    int count = 0;
    if (fits_get_num_rows(f, &rows, &status) ||
        fits_get_num_cols(f, &count, &status)) {
        fail(path, status);
    }
    Fits_table table;
    table.name = name;
    for (int c = 1; c <= count; ++c) {
        char key[FLEN_KEYWORD];
        char value[FLEN_VALUE];
        Table_column column;
        fits_make_keyn("TTYPE", c, key, &status);
        if (fits_read_key(f, TSTRING, key, value, nullptr, &status)) {
            fail(path, status);
        }
        column.name = value;
        fits_make_keyn("TUNIT", c, key, &status);
        int no_unit = 0;
        if (!fits_read_key(f, TSTRING, key, value, nullptr, &no_unit)) {
            column.unit = value;
        }
        int type = 0;
        long repeat = 0;
        long width = 0;
        if (fits_get_coltype(f, c, &type, &repeat, &width, &status)) {
            fail(path, status);
        }
        if (type == TSTRING) {
            column.is_text = true;
            const std::size_t wide = static_cast<std::size_t>(width);
            std::vector<char> buffer(
                static_cast<std::size_t>(rows) * (wide + 1) + 1);
            std::vector<char *> words(static_cast<std::size_t>(rows));
            for (std::size_t r = 0; r < words.size(); ++r) {
                words[r] = buffer.data() + r * (wide + 1);
            }
            char blank[] = "";
            if (rows > 0 && fits_read_col(f, TSTRING, c, 1, 1,
                static_cast<LONGLONG>(rows), blank, words.data(), nullptr,
                &status)) {
                fail(path, status);
            }
            for (char *word : words) {
                // FITS pads a word with spaces, so trailing ones carry
                // nothing; an empty word comes back as 1 space.
                std::string text = word;
                while (!text.empty() && text.back() == ' ') {
                    text.pop_back();
                }
                column.text.push_back(std::move(text));
            }
            table.columns.push_back(std::move(column));
            continue;
        }
        column.integer = type == TLONG || type == TINT32BIT ||
            type == TSHORT || type == TBYTE;
        column.values.resize(static_cast<std::size_t>(rows));
        if (rows > 0 && fits_read_col(f, TDOUBLE, c, 1, 1,
            static_cast<LONGLONG>(rows), nullptr, column.values.data(),
            nullptr, &status)) {
            fail(path, status);
        }
        table.columns.push_back(std::move(column));
    }
    return table;
}

// Edits the primary header where it stands: deletes the cards `remove` answers
// true for (never those of the pixel layout; an empty `remove` deletes none),
// then sets `cards` and appends the history lines.
void
update_fits_header(const std::string &path,
    const std::function<bool(const std::string &)> &remove,
    const std::vector<Card> &cards, const std::vector<std::string> &history)
{
    int status = 0;
    File_guard guard;
    if (fits_open_diskfile(&guard.file, path.c_str(), READWRITE, &status)) {
        fail(path, status);
    }
    fitsfile *f = guard.file;
    fits_movabs_hdu(f, 1, nullptr, &status);
    // From the last card back, so a deletion does not renumber the cards
    // still to be looked at.
    int count = 0;
    fits_get_hdrspace(f, &count, nullptr, &status);
    for (int n = count; n >= 1 && status == 0; --n) {
        char name[FLEN_KEYWORD] = "";
        char value[FLEN_VALUE] = "";
        fits_read_keyn(f, n, name, value, nullptr, &status);
        if (status == 0 && remove && !is_structural(name) && remove(name)) {
            fits_delete_record(f, n, &status);
        }
    }
    for (Card card : cards) {
        card.raw.clear();
        write_card(f, card, &status);
    }
    for (const std::string &line : history) {
        fits_write_history(f, line.c_str(), &status);
    }
    if (status != 0) {
        fail(path, status);
    }
    fitsfile *closing = guard.file;
    guard.file = nullptr;
    if (fits_close_file(closing, &status)) {
        fail(path, status);
    }
}

}  // namespace objectica
