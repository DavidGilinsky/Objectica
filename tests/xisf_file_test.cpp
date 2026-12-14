// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/xisf_file_test.cpp
// Purpose:       Tests for read_xisf on files written for the purpose: the
//                float and integer forms, unit scaling, embedded keywords,
//                and refusal of every unsupported feature.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "fits_file.hpp"
#include "fits_fixture.hpp"
#include "test_util.hpp"
#include "xisf_file.hpp"

namespace {

using objectica::Fits_frame;

// Writes a monolithic XISF file: preamble, XML header padded to `data_at`,
// then the raw sample bytes. `image_attrs` goes inside the <Image> tag, with
// "@LOC@" replaced by the attachment location.
void
write_xisf(const std::string &path, const std::string &image_attrs,
    const std::string &children, const std::vector<char> &data,
    bool truncate_data = false)
{
    const std::size_t data_at = 4096;
    std::string attrs = image_attrs;
    const std::string loc = "attachment:" + std::to_string(data_at) + ":" +
        std::to_string(data.size());
    const std::size_t at = attrs.find("@LOC@");
    if (at != std::string::npos) {
        attrs.replace(at, 5, loc);
    }
    const std::string xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<xisf version=\"1.0\" xmlns=\"http://www.pixinsight.com/xisf\">\n"
        "<Image " + attrs + ">\n" + children + "</Image>\n</xisf>\n";
    std::ofstream out(path, std::ios::binary);
    out.write("XISF0100", 8);
    const std::uint32_t n = static_cast<std::uint32_t>(xml.size());
    char len[4] = {static_cast<char>(n & 0xff),
        static_cast<char>((n >> 8) & 0xff),
        static_cast<char>((n >> 16) & 0xff),
        static_cast<char>((n >> 24) & 0xff)};
    out.write(len, 4);
    out.write("\0\0\0\0", 4);
    out.write(xml.data(), static_cast<std::streamsize>(xml.size()));
    const std::string pad(data_at - 16 - xml.size(), '\0');
    out.write(pad.data(), static_cast<std::streamsize>(pad.size()));
    const std::size_t count = truncate_data ? data.size() / 2 : data.size();
    out.write(data.data(), static_cast<std::streamsize>(count));
}

// The values as raw bytes in this machine's byte order, for write_xisf.
template <typename T>
std::vector<char>
samples(const std::vector<T> &values)
{
    std::vector<char> raw(values.size() * sizeof(T));
    std::memcpy(raw.data(), values.data(), raw.size());
    return raw;
}

// True when read_xisf refuses the file with a std::runtime_error whose
// message contains both `expect` and the path.
bool
refuses(const std::string &path, const std::string &expect)
{
    try {
        objectica::read_xisf(path, true);
    } catch (const std::runtime_error &e) {
        const std::string what = e.what();
        return what.find(expect) != std::string::npos &&
            what.find(path) != std::string::npos;
    }
    return false;
}

}  // namespace

// Runs the read_xisf tests on files written to a temporary path: Float32
// with keywords, the other sample formats and their scaling, and every
// refusal.
int
main()
{
    const std::string path = test::temp_path("image.xisf");
    const std::string keywords =
        "<FITSKeyword name=\"IMAGETYP\" value=\"'Master Dark'\" "
        "comment=\"Type of image\"/>\n"
        "<FITSKeyword name=\"EXPTIME\" value=\"300.00\" comment=\"s\"/>\n"
        "<FITSKeyword name=\"OBJECT\" value=\"'A &amp; B'\" comment=\"\"/>\n"
        "<FITSKeyword name=\"COMMENT\" value=\"\" comment=\"a remark\"/>\n"
        "<Property id=\"x\" type=\"Int32\" value=\"1\"/>\n";

    // ---- Float32 in PixInsight's 0 to 1 range, 3 x 2 ----
    const std::vector<float> f32 = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f, 0.125f};
    write_xisf(path, "geometry=\"3:2:1\" sampleFormat=\"Float32\" "
        "bounds=\"0:1\" colorSpace=\"Gray\" location=\"@LOC@\"", keywords,
        samples(f32));
    {
        const Fits_frame frame = objectica::read_xisf(path, true);
        test::check_eq(frame.image.width, 3L, "width");
        test::check_eq(frame.image.height, 2L, "height");
        test::check(frame.image.pixels == f32, "float pixels read exactly");
        test::check(frame.adu_scale == 65535.0,
            "0 to 1 float scales by 65535");
        test::check_eq(frame.image.at(1, 1), 1.0f, "row order as stored");
        const objectica::Header &h = frame.header;
        test::check_eq(h.text("IMAGETYP").value_or("?"),
            std::string("Master Dark"), "quoted keyword value is unquoted");
        test::check(h.find("IMAGETYP") && h.find("IMAGETYP")->is_string,
            "and marked as text");
        test::check(h.number("EXPTIME").value_or(0) == 300.0,
            "numeric keyword");
        test::check_eq(h.text("OBJECT").value_or("?"), std::string("A & B"),
            "XML entities are decoded");
        test::check_eq(h.cards().size(), std::size_t(4),
            "4 keywords; the Property element is not one");

        const Fits_frame header_only = objectica::read_xisf(path, false);
        test::check(header_only.image.pixels.empty() &&
            header_only.image.width == 3, "header-only read");
        // The dispatcher picks XISF by the file name.
        const Fits_frame by_name = objectica::read_frame(path, true);
        test::check(by_name.image.pixels == f32, "read_frame reads .xisf");
    }

    // ---- other sample formats ----
    write_xisf(path, "geometry=\"2:2:1\" sampleFormat=\"UInt16\" "
        "location=\"@LOC@\"", "",
        samples<std::uint16_t>({0, 1000, 40000, 65535}));
    {
        const Fits_frame frame = objectica::read_xisf(path, true);
        test::check(frame.adu_scale == 1.0, "UInt16 is already camera units");
        test::check(frame.image.pixels ==
            std::vector<float>({0.0f, 1000.0f, 40000.0f, 65535.0f}),
            "UInt16 pixels");
    }
    write_xisf(path, "geometry=\"2:1:1\" sampleFormat=\"Float64\" "
        "bounds=\"0:65535\" location=\"@LOC@\"", "",
        samples<double>({100.5, 2000.25}));
    {
        const Fits_frame frame = objectica::read_xisf(path, true);
        test::check(frame.adu_scale == 1.0,
            "a float file bounded 0 to 65535 needs no scaling");
        test::check(frame.image.pixels ==
            std::vector<float>({100.5f, 2000.25f}), "Float64 pixels");
    }
    write_xisf(path, "geometry=\"2:1:1\" sampleFormat=\"UInt8\" "
        "location=\"@LOC@\"", "", samples<std::uint8_t>({0, 255}));
    test::check(objectica::read_xisf(path, true).adu_scale == 257.0,
        "UInt8 scales by 65535 / 255");

    // ---- refusals: each names the file and the feature ----
    const std::vector<char> four = samples<float>({1, 2, 3, 4});
    write_xisf(path, "geometry=\"2:2:3\" sampleFormat=\"Float32\" "
        "location=\"@LOC@\"", "", four);
    test::check(refuses(path, "channels"), "color image refused");
    write_xisf(path, "geometry=\"2:2:1\" sampleFormat=\"Float32\" "
        "compression=\"zlib:16\" location=\"@LOC@\"", "", four);
    test::check(refuses(path, "compressed"), "compressed image refused");
    write_xisf(path, "geometry=\"2:2:1\" sampleFormat=\"Float32\" "
        "byteOrder=\"big\" location=\"@LOC@\"", "", four);
    test::check(refuses(path, "big-endian"), "big-endian refused");
    write_xisf(path, "geometry=\"2:2:1\" sampleFormat=\"Float32\" "
        "location=\"inline:base64\"", "", four);
    test::check(refuses(path, "location"), "inline data refused");
    write_xisf(path, "geometry=\"2:2:1\" sampleFormat=\"Complex32\" "
        "location=\"@LOC@\"", "", four);
    test::check(refuses(path, "Complex32"), "unknown sample format refused");
    write_xisf(path, "geometry=\"2:2:1\" sampleFormat=\"Float32\" "
        "bounds=\"-1:1\" location=\"@LOC@\"", "", four);
    test::check(refuses(path, "bounds"), "non-zero lower bound refused");
    write_xisf(path, "geometry=\"3:2:1\" sampleFormat=\"Float32\" "
        "location=\"@LOC@\"", "", four);
    test::check(refuses(path, "geometry"),
        "attachment size that does not fit the geometry refused");
    write_xisf(path, "geometry=\"2:2:1\" sampleFormat=\"Float32\" "
        "location=\"@LOC@\"", "", four, true);
    test::check(refuses(path, "ends inside"), "truncated pixel data refused");

    {
        std::ofstream out(path, std::ios::binary);
        out << "SIMPLE  =                    T this is not XISF at all";
    }
    test::check(refuses(path, "not a monolithic XISF"), "wrong signature");
    {
        std::ofstream out(path, std::ios::binary);
        out.write("XISF0100", 8);
        out.write("\x20\0\0\0\0\0\0\0", 8);
        out << "<xisf><Image geometry=";
    }
    test::check(refuses(path, "ends inside the XISF header") ||
        refuses(path, "well-formed"), "broken header");
    test::check(refuses("/no/such/file.xisf", "cannot open"),
        "missing file");

    std::remove(path.c_str());
    return test::test_result();
}
