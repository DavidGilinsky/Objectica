// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/png_file.cpp
// Purpose:       Writing a small 8-bit gray picture as PNG.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "png_file.hpp"

#include <fstream>
#include <stdexcept>

#include <zlib.h>

namespace objectica {

namespace {

const long k_largest_side = 16384;

// A 32-bit number as 4 bytes, the most significant first, added to `out`.
void
put_u32(std::string &out, unsigned long value)
{
    out.push_back(static_cast<char>((value >> 24) & 0xff));
    out.push_back(static_cast<char>((value >> 16) & 0xff));
    out.push_back(static_cast<char>((value >> 8) & 0xff));
    out.push_back(static_cast<char>(value & 0xff));
}

// One chunk added to `out`: the length of the data, the 4-letter type, the
// data, and the CRC-32 of type and data together.
void
put_chunk(std::string &out, const char *type, const std::string &data)
{
    put_u32(out, static_cast<unsigned long>(data.size()));
    std::string body(type, 4);
    body += data;
    out += body;
    put_u32(out, crc32(0L, reinterpret_cast<const Bytef *>(body.data()),
        static_cast<uInt>(body.size())));
}

}  // namespace

// Builds the file in memory: signature, IHDR, IDAT, IEND.
std::string
png_gray(long width, long height, const std::vector<unsigned char> &pixels)
{
    if (width < 1 || height < 1 || width > k_largest_side ||
        height > k_largest_side) {
        throw std::invalid_argument("png: a side must be from 1 to 16384");
    }
    if (pixels.size() != static_cast<std::size_t>(width * height)) {
        throw std::invalid_argument("png: the pixels do not match the size");
    }
    // Each row with its filter byte in front: 0, the row as it is.
    std::string raw;
    raw.reserve(static_cast<std::size_t>((width + 1) * height));
    for (long y = 0; y < height; ++y) {
        raw.push_back('\0');
        raw.append(reinterpret_cast<const char *>(pixels.data()) +
            y * width, static_cast<std::size_t>(width));
    }
    uLongf packed_size = compressBound(static_cast<uLong>(raw.size()));
    std::string packed(packed_size, '\0');
    if (compress2(reinterpret_cast<Bytef *>(packed.data()), &packed_size,
            reinterpret_cast<const Bytef *>(raw.data()),
            static_cast<uLong>(raw.size()), Z_DEFAULT_COMPRESSION) != Z_OK) {
        throw std::runtime_error("png: compression failed");
    }
    packed.resize(packed_size);

    std::string out("\x89PNG\r\n\x1a\n", 8);
    std::string header;
    put_u32(header, static_cast<unsigned long>(width));
    put_u32(header, static_cast<unsigned long>(height));
    header.push_back(8);    // bit depth
    header.push_back(0);    // color type: gray
    header.push_back(0);    // compression method: deflate
    header.push_back(0);    // filter method: the standard one
    header.push_back(0);    // not interlaced
    put_chunk(out, "IHDR", header);
    put_chunk(out, "IDAT", packed);
    put_chunk(out, "IEND", std::string());
    return out;
}

// Writes the file's bytes to disk.
void
write_png_gray(const std::string &path, long width, long height,
    const std::vector<unsigned char> &pixels)
{
    const std::string bytes = png_gray(width, height, pixels);
    std::ofstream out(path, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!out) {
        throw std::runtime_error("cannot write " + path);
    }
}

}  // namespace objectica
