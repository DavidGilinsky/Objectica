// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/png_file_test.cpp
// Purpose:       Tests of the PNG writer: the bytes it writes are read
//                back by a reader written apart from it, pixel for pixel.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The reader here follows the file layout on its own: it checks the
// signature, walks the chunks checking each CRC with a CRC-32 computed bit
// by bit in this file (not zlib's), inflates the IDAT data, and undoes the
// row filter. It shares zlib's inflate with nothing in the writer, which
// uses deflate.
//
// usage: png_file_test <work folder>

#include <cstdint>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <zlib.h>

#include "png_file.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// The CRC-32 of PNG and zlib (polynomial 0xedb88320, reflected), 1 bit at
// a time.
std::uint32_t
crc_of(const std::string &bytes)
{
    std::uint32_t crc = 0xffffffffu;
    for (const char c : bytes) {
        crc ^= static_cast<unsigned char>(c);
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1u) != 0 ? 0xedb88320u : 0u);
        }
    }
    return crc ^ 0xffffffffu;
}

// 4 bytes at `at`, the most significant first.
std::uint32_t
u32_at(const std::string &bytes, std::size_t at)
{
    return (static_cast<std::uint32_t>(static_cast<unsigned char>(
        bytes.at(at))) << 24) |
        (static_cast<std::uint32_t>(static_cast<unsigned char>(
        bytes.at(at + 1))) << 16) |
        (static_cast<std::uint32_t>(static_cast<unsigned char>(
        bytes.at(at + 2))) << 8) |
        static_cast<std::uint32_t>(static_cast<unsigned char>(
        bytes.at(at + 3)));
}

// What the reader found.
struct Read_back {
    long width = 0;
    long height = 0;
    std::vector<unsigned char> pixels;
    std::vector<std::string> chunks;    // the chunk types, in order
};

// Reads an 8-bit gray PNG whose rows all use filter type 0. Throws
// std::runtime_error naming what is wrong with the file.
Read_back
read_png(const std::string &bytes)
{
    if (bytes.substr(0, 8) != std::string("\x89PNG\r\n\x1a\n", 8)) {
        throw std::runtime_error("no PNG signature");
    }
    Read_back out;
    std::string packed;
    std::size_t at = 8;
    while (at < bytes.size()) {
        const std::uint32_t length = u32_at(bytes, at);
        const std::string type = bytes.substr(at + 4, 4);
        const std::string data = bytes.substr(at + 8, length);
        if (data.size() != length) {
            throw std::runtime_error("a chunk runs past the end");
        }
        if (crc_of(type + data) != u32_at(bytes, at + 8 + length)) {
            throw std::runtime_error("a wrong CRC in " + type);
        }
        out.chunks.push_back(type);
        if (type == "IHDR") {
            if (length != 13) {
                throw std::runtime_error("IHDR is not 13 bytes");
            }
            out.width = static_cast<long>(u32_at(data, 0));
            out.height = static_cast<long>(u32_at(data, 4));
            if (data.substr(8) != std::string("\x08\x00\x00\x00\x00", 5)) {
                throw std::runtime_error("not 8-bit gray, not interlaced");
            }
        } else if (type == "IDAT") {
            packed += data;
        }
        at += 12 + length;
    }
    std::string raw(static_cast<std::size_t>((out.width + 1) * out.height),
        '\0');
    uLongf raw_size = static_cast<uLongf>(raw.size());
    if (uncompress(reinterpret_cast<Bytef *>(raw.data()), &raw_size,
            reinterpret_cast<const Bytef *>(packed.data()),
            static_cast<uLong>(packed.size())) != Z_OK ||
        raw_size != raw.size()) {
        throw std::runtime_error("the data does not inflate to the size");
    }
    for (long y = 0; y < out.height; ++y) {
        const std::size_t row = static_cast<std::size_t>(y * (out.width + 1));
        if (raw[row] != '\0') {
            throw std::runtime_error("a row filter other than 0");
        }
        for (long x = 0; x < out.width; ++x) {
            out.pixels.push_back(static_cast<unsigned char>(
                raw[row + 1 + static_cast<std::size_t>(x)]));
        }
    }
    return out;
}

// A picture whose every pixel differs from its neighbors in a way that
// shows a swap of rows and columns or a row out of place.
std::vector<unsigned char>
pattern(long width, long height)
{
    std::vector<unsigned char> pixels;
    for (long y = 0; y < height; ++y) {
        for (long x = 0; x < width; ++x) {
            pixels.push_back(static_cast<unsigned char>(
                (x * 7 + y * 31 + (x * y) % 5) % 256));
        }
    }
    return pixels;
}

// True when calling `f` throws an exception of type E.
template <typename E, typename F>
bool
throws(F f)
{
    try {
        f();
    } catch (const E &) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

}  // namespace

// Writes pictures of several sizes and reads each back; checks the CRC
// against a published value, the refusals, and the file on disk. The
// argument is a folder to write in.
int
main(int argc, char **argv)
{
    const std::string work = argc > 1 ? argv[1] : ".";

    // The reader's own CRC, against the check value every description of
    // CRC-32 gives for the 9 characters "123456789".
    test::check_eq(crc_of("123456789"), std::uint32_t(0xcbf43926u),
        "the test's CRC-32 gives the standard check value");

    const long sizes[][2] = {{1, 1}, {1, 7}, {7, 1}, {16, 16}, {257, 3},
        {300, 200}, {64, 513}};
    for (const auto &size : sizes) {
        const long w = size[0];
        const long h = size[1];
        const std::vector<unsigned char> pixels = pattern(w, h);
        const std::string label = std::to_string(w) + " x " +
            std::to_string(h);
        try {
            const Read_back back = read_png(png_gray(w, h, pixels));
            test::check_eq(back.width, w, label + ": width");
            test::check_eq(back.height, h, label + ": height");
            test::check(back.pixels == pixels,
                label + ": every pixel as it was given");
            test::check(back.chunks == std::vector<std::string>{"IHDR",
                "IDAT", "IEND"}, label + ": IHDR, IDAT, IEND in order");
        } catch (const std::exception &e) {
            test::check(false, label + ": " + e.what());
        }
    }
    // The extremes of value survive.
    {
        const std::vector<unsigned char> ends = {0, 255, 255, 0, 128, 1};
        const Read_back back = read_png(png_gray(3, 2, ends));
        test::check(back.pixels == ends, "0 and 255 survive");
    }
    // A flat picture packs to far less than its size.
    {
        const std::vector<unsigned char> flat(256 * 256, 40);
        test::check(png_gray(256, 256, flat).size() < 2000,
            "a flat picture is compressed");
    }

    test::check(throws<std::invalid_argument>([] {
        png_gray(0, 5, {});
    }), "a width of 0 is refused");
    test::check(throws<std::invalid_argument>([] {
        png_gray(5, -1, {});
    }), "a negative height is refused");
    test::check(throws<std::invalid_argument>([] {
        png_gray(16385, 1, std::vector<unsigned char>(16385));
    }), "a side over 16384 is refused");
    test::check(throws<std::invalid_argument>([] {
        png_gray(4, 4, std::vector<unsigned char>(15));
    }), "too few pixels are refused");
    test::check(throws<std::invalid_argument>([] {
        png_gray(4, 4, std::vector<unsigned char>(17));
    }), "too many pixels are refused");

    const std::string path = work + "/png_file_test.png";
    write_png_gray(path, 16, 16, pattern(16, 16));
    std::ifstream in(path, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    test::check(text.str() == png_gray(16, 16, pattern(16, 16)),
        "the file holds the same bytes");
    test::check(throws<std::runtime_error>([&work] {
        write_png_gray(work + "/no_such_folder/x.png", 1, 1, {0});
    }), "a file that cannot be written is an error");
    std::remove(path.c_str());
    return test::test_result();
}
