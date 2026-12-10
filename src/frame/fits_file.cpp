// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/fits_file.cpp
// Purpose:       Implementation of Header and read_fits over CFITSIO.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "fits_file.hpp"

#include <cstdlib>
#include <stdexcept>

#include <fitsio.h>

namespace objectica {

namespace {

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

    ~File_guard()
    {
        if (file != nullptr) {
            int status = 0;
            fits_close_file(file, &status);
        }
    }
};

}  // namespace

void
Header::add(Card card)
{
    cards_.push_back(std::move(card));
}

const std::vector<Card> &
Header::cards() const
{
    return cards_;
}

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

bool
Header::has(const std::string &key) const
{
    return find(key) != nullptr;
}

std::optional<std::string>
Header::text(const std::string &key) const
{
    const Card *c = find(key);
    if (c == nullptr || c->value.empty()) {
        return std::nullopt;
    }
    return c->value;
}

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

Fits_frame
read_fits(const std::string &path, bool with_pixels)
{
    int status = 0;
    File_guard guard;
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

    Fits_frame frame;
    int card_count = 0;
    if (fits_get_hdrspace(f, &card_count, nullptr, &status)) {
        fail(path, status);
    }
    for (int i = 1; i <= card_count; ++i) {
        char key[FLEN_KEYWORD];
        char value[FLEN_VALUE];
        char comment[FLEN_COMMENT];
        if (fits_read_keyn(f, i, key, value, comment, &status)) {
            fail(path, status);
        }
        Card card;
        card.key = key;
        card.comment = trim(comment);
        const std::string raw = trim(value);
        if (!raw.empty() && raw[0] == '\'') {
            card.is_string = true;
            card.value = unquote(raw);
        } else {
            card.value = raw;
        }
        frame.header.add(std::move(card));
    }

    frame.image.width = naxes[0];
    frame.image.height = naxes[1];
    if (with_pixels) {
        const long long count =
            static_cast<long long>(naxes[0]) * naxes[1];
        frame.image.pixels.resize(static_cast<std::size_t>(count));
        long first[3] = {1, 1, 1};
        int any_null = 0;
        if (fits_read_pix(f, TFLOAT, first, count, nullptr,
            frame.image.pixels.data(), &any_null, &status)) {
            fail(path, status);
        }
    }
    return frame;
}

}  // namespace objectica
