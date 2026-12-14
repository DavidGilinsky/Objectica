// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/xisf_file.cpp
// Purpose:       Implementation of read_xisf: the binary preamble, the XML
//                header through libxml2, and the pixel attachment.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "xisf_file.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <vector>

#include <libxml/parser.h>
#include <libxml/tree.h>

namespace objectica {

namespace {

// Throws std::runtime_error of the path and the reason.
[[noreturn]] void
fail(const std::string &path, const std::string &why)
{
    throw std::runtime_error(path + ": " + why);
}

struct Doc_guard {
    xmlDocPtr doc = nullptr;

    // Frees the document if one is held.
    ~Doc_guard()
    {
        if (doc != nullptr) {
            xmlFreeDoc(doc);
        }
    }
};

// The node's attribute of this name, or an empty string if it has none.
std::string
attr(xmlNodePtr node, const char *name)
{
    xmlChar *value = xmlGetProp(node, reinterpret_cast<const xmlChar *>(name));
    if (value == nullptr) {
        return "";
    }
    std::string out(reinterpret_cast<const char *>(value));
    xmlFree(value);
    return out;
}

// True when the node is an element of this name.
bool
named(xmlNodePtr node, const char *name)
{
    return node->type == XML_ELEMENT_NODE &&
        std::strcmp(reinterpret_cast<const char *>(node->name), name) == 0;
}

// Depth-first search for the first element with this name.
xmlNodePtr
find_element(xmlNodePtr node, const char *name)
{
    for (xmlNodePtr n = node; n != nullptr; n = n->next) {
        if (named(n, name)) {
            return n;
        }
        xmlNodePtr below = find_element(n->children, name);
        if (below != nullptr) {
            return below;
        }
    }
    return nullptr;
}

// Splits the text at every `sep`. Empty pieces are kept, so an empty text
// gives 1 empty piece.
std::vector<std::string>
split(const std::string &s, char sep)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) {
            out.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    out.push_back(cur);
    return out;
}

// The text without the spaces at either end.
std::string
trim(const std::string &s)
{
    std::size_t b = 0;
    std::size_t e = s.size();
    while (b < e && s[b] == ' ') {
        ++b;
    }
    while (e > b && s[e - 1] == ' ') {
        --e;
    }
    return s.substr(b, e - b);
}

// Converts `count` samples of type T at `raw` to float.
template <typename T>
void
convert(const std::vector<char> &raw, std::vector<float> &out)
{
    const std::size_t count = raw.size() / sizeof(T);
    out.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        T v;
        std::memcpy(&v, raw.data() + i * sizeof(T), sizeof(T));
        out[i] = static_cast<float>(v);
    }
}

}  // namespace

// Reads the header and, when `with_pixels` is true, the pixels of the first
// image of a monolithic XISF file. Throws std::runtime_error naming the file
// for anything malformed or unsupported.
Fits_frame
read_xisf(const std::string &path, bool with_pixels)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        fail(path, "cannot open");
    }
    char preamble[16];
    in.read(preamble, sizeof preamble);
    if (!in || std::memcmp(preamble, "XISF0100", 8) != 0) {
        fail(path, "not a monolithic XISF 1.0 file");
    }
    // Header length: 4 bytes, little-endian, then 4 reserved bytes.
    std::uint32_t length = 0;
    for (int i = 3; i >= 0; --i) {
        length = (length << 8) |
            static_cast<unsigned char>(preamble[8 + i]);
    }
    if (length == 0 || length > 256u * 1024u * 1024u) {
        fail(path, "implausible XISF header length");
    }
    std::string xml(length, '\0');
    in.read(&xml[0], length);
    if (!in) {
        fail(path, "file ends inside the XISF header");
    }

    Doc_guard guard;
    guard.doc = xmlReadMemory(xml.data(), static_cast<int>(xml.size()),
        "xisf", nullptr, XML_PARSE_NONET | XML_PARSE_NOERROR |
        XML_PARSE_NOWARNING | XML_PARSE_HUGE);
    if (guard.doc == nullptr) {
        fail(path, "the XISF header is not well-formed XML");
    }
    xmlNodePtr image = find_element(xmlDocGetRootElement(guard.doc), "Image");
    if (image == nullptr) {
        fail(path, "the XISF file holds no image");
    }

    const std::vector<std::string> geometry =
        split(attr(image, "geometry"), ':');
    if (geometry.size() != 3) {
        fail(path, "only 2-dimensional XISF images are supported");
    }
    const long width = std::atol(geometry[0].c_str());
    const long height = std::atol(geometry[1].c_str());
    const long channels = std::atol(geometry[2].c_str());
    if (width <= 0 || height <= 0) {
        fail(path, "XISF geometry '" + attr(image, "geometry") +
            "' is not usable");
    }
    if (channels != 1) {
        fail(path, "XISF image has " + geometry[2] +
            " channels; only 1 is supported");
    }
    if (!attr(image, "compression").empty()) {
        fail(path, "compressed XISF (" + attr(image, "compression") +
            ") is not supported");
    }
    const std::string byte_order = attr(image, "byteOrder");
    if (!byte_order.empty() && byte_order != "little") {
        fail(path, "big-endian XISF is not supported");
    }
    const std::vector<std::string> location =
        split(attr(image, "location"), ':');
    if (location.size() != 3 || location[0] != "attachment") {
        fail(path, "XISF image location '" + attr(image, "location") +
            "' is not supported; only attachments are");
    }
    const long long position = std::atoll(location[1].c_str());
    const long long size = std::atoll(location[2].c_str());

    const std::string format = attr(image, "sampleFormat");
    std::size_t sample_bytes = 0;
    bool floating = false;
    double integer_max = 0.0;
    if (format == "UInt8") {
        sample_bytes = 1;
        integer_max = 255.0;
    } else if (format == "UInt16") {
        sample_bytes = 2;
        integer_max = 65535.0;
    } else if (format == "UInt32") {
        sample_bytes = 4;
        integer_max = 4294967295.0;
    } else if (format == "Float32") {
        sample_bytes = 4;
        floating = true;
    } else if (format == "Float64") {
        sample_bytes = 8;
        floating = true;
    } else {
        fail(path, "XISF sample format '" + format + "' is not supported");
    }
    const long long expected =
        static_cast<long long>(width) * height *
        static_cast<long long>(sample_bytes);
    if (size != expected || position < 16 + static_cast<long long>(length)) {
        fail(path, "XISF attachment size or position does not fit the "
            "image geometry");
    }

    Fits_frame frame;
    frame.image.width = width;
    frame.image.height = height;
    if (floating) {
        // bounds="low:high"; absent means 0 to 1.
        double high = 1.0;
        const std::vector<std::string> bounds =
            split(attr(image, "bounds"), ':');
        if (bounds.size() == 2) {
            high = std::atof(bounds[1].c_str());
            if (std::atof(bounds[0].c_str()) != 0.0 || high <= 0.0) {
                fail(path, "XISF bounds '" + attr(image, "bounds") +
                    "' are not supported; the lower bound must be 0");
            }
        }
        frame.adu_scale = 65535.0 / high;
    } else {
        frame.adu_scale = 65535.0 / integer_max;
    }

    for (xmlNodePtr n = image->children; n != nullptr; n = n->next) {
        if (!named(n, "FITSKeyword")) {
            continue;
        }
        Card card;
        card.key = attr(n, "name");
        card.comment = attr(n, "comment");
        const std::string raw = trim(attr(n, "value"));
        if (raw.size() >= 2 && raw.front() == '\'' && raw.back() == '\'') {
            card.is_string = true;
            card.value = trim(raw.substr(1, raw.size() - 2));
        } else {
            card.value = raw;
        }
        frame.header.add(std::move(card));
    }

    if (with_pixels) {
        std::vector<char> raw(static_cast<std::size_t>(size));
        in.seekg(position);
        in.read(raw.data(), size);
        if (!in) {
            fail(path, "file ends inside the pixel data");
        }
        if (format == "UInt8") {
            convert<std::uint8_t>(raw, frame.image.pixels);
        } else if (format == "UInt16") {
            convert<std::uint16_t>(raw, frame.image.pixels);
        } else if (format == "UInt32") {
            convert<std::uint32_t>(raw, frame.image.pixels);
        } else if (format == "Float32") {
            convert<float>(raw, frame.image.pixels);
        } else {
            convert<double>(raw, frame.image.pixels);
        }
    }
    return frame;
}

}  // namespace objectica
