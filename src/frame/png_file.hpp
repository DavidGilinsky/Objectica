// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/png_file.hpp
// Purpose:       Writing a small 8-bit gray picture as PNG, for a browser
//                to show.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Source: the PNG specification, W3C Recommendation, third edition
// (https://www.w3.org/TR/png-3/, saved as evidence/m4/png/png-3.html):
// "The IHDR chunk shall be the first chunk in the PNG datastream. It
// contains: Width 4 bytes Height 4 bytes Bit depth 1 byte Color type 1
// byte Compression method 1 byte Filter method 1 byte Interlace method 1
// byte". What is written is the
// least a valid file needs: the 8-byte signature, an IHDR chunk (bit depth
// 8, color type 0 for gray, no interlace), 1 IDAT chunk holding the rows
// as a zlib stream, each row preceded by filter type 0 (none), and an IEND
// chunk. Each chunk carries the CRC-32 of its type and data. Compression
// and both checksums come from zlib, which the program already links.
//
// Validity: 8-bit gray only, a width and height from 1 to 16384. The
// pictures made here are for looking at, never for measuring.
//
// Tested by reading the bytes back with a reader written apart from this
// code (tests/png_file_test.cpp), and by hand with a general library.
#pragma once

#include <string>
#include <vector>

namespace objectica {

// The bytes of a PNG file for `pixels`, which holds `height` rows of
// `width` values, the first row at the top, 0 black and 255 white. Throws
// std::invalid_argument when the size is out of range or `pixels` is not
// width x height long, and std::runtime_error if compression fails.
std::string png_gray(long width, long height,
    const std::vector<unsigned char> &pixels);

// The same, written to a file. Throws std::runtime_error when the file
// cannot be written.
void write_png_gray(const std::string &path, long width, long height,
    const std::vector<unsigned char> &pixels);

}  // namespace objectica
