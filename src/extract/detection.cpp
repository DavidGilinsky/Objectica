// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/extract/detection.cpp
// Purpose:       Builds the detection image from a calibrated frame.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "detection.hpp"

#include <stdexcept>

#include "parallel.hpp"

namespace objectica {

// A monochrome frame is copied; on a mosaic each 2 x 2 cell's 2 green
// pixels are averaged into 1 detection pixel. A detection pixel is flagged
// when any frame pixel behind it is bad or saturated. Throws also when the
// frame or the bad pixel map has the wrong number of pixels.
Detection_image
make_detection_image(const Image &frame, const Cfa_layout *layout,
    const std::vector<std::uint8_t> *bad_flags, float saturation,
    unsigned threads)
{
    const std::size_t count =
        static_cast<std::size_t>(frame.width * frame.height);
    if (frame.pixels.size() != count) {
        throw std::runtime_error("detection image: frame has no pixels");
    }
    if (bad_flags != nullptr && bad_flags->size() != count) {
        throw std::runtime_error(
            "detection image: bad pixel map does not match the frame's size");
    }

    Detection_image out;
    if (layout == nullptr) {
        out.step = 1;
        out.averaged = 1;
        out.image = frame;
        out.flags.assign(count, 0);
        for (std::size_t i = 0; i < count; ++i) {
            std::uint8_t f = 0;
            if (bad_flags != nullptr && (*bad_flags)[i] != 0) {
                f |= k_det_bad;
            }
            if (frame.pixels[i] >= saturation) {
                f |= k_det_saturated;
            }
            out.flags[i] = f;
        }
    } else {
        const auto greens = green_positions(*layout);
        if (!greens) {
            throw std::runtime_error("detection image: the color mosaic '" +
                cfa_text(*layout) + "' does not have 2 green positions");
        }
        // Position i of the 2 x 2 cell is column i % 2, row i / 2.
        const long ax = greens->first % 2;
        const long ay = greens->first / 2;
        const long bx = greens->second % 2;
        const long by = greens->second / 2;
        const long w = frame.width / 2;
        const long h = frame.height / 2;
        out.step = 2;
        out.averaged = 2;
        out.image.width = w;
        out.image.height = h;
        out.image.pixels.assign(static_cast<std::size_t>(w * h), 0.0f);
        out.flags.assign(static_cast<std::size_t>(w * h), 0);
        parallel_ranges(h, threads, [&](long begin, long end) {
            for (long y = begin; y < end; ++y) {
                for (long x = 0; x < w; ++x) {
                    const std::size_t ia = static_cast<std::size_t>(
                        (2 * y + ay) * frame.width + 2 * x + ax);
                    const std::size_t ib = static_cast<std::size_t>(
                        (2 * y + by) * frame.width + 2 * x + bx);
                    const float a = frame.pixels[ia];
                    const float b = frame.pixels[ib];
                    std::uint8_t f = 0;
                    if (bad_flags != nullptr &&
                        ((*bad_flags)[ia] != 0 || (*bad_flags)[ib] != 0)) {
                        f |= k_det_bad;
                    }
                    if (a >= saturation || b >= saturation) {
                        f |= k_det_saturated;
                    }
                    const std::size_t o =
                        static_cast<std::size_t>(y * w + x);
                    out.image.pixels[o] = 0.5f * (a + b);
                    out.flags[o] = f;
                }
            }
        });
    }
    for (std::uint8_t f : out.flags) {
        out.bad += (f & k_det_bad) != 0;
        out.saturated += (f & k_det_saturated) != 0;
    }
    return out;
}

}  // namespace objectica
