// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/master_test.cpp
// Purpose:       Tests for master building: the pixel combination rule
//                against a plain reference, outlier rejection, strip-wise
//                stacking with a tiny buffer, flat subtraction and
//                normalization, reading real files by rows, and the checks
//                on input frames.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

#include "calibrate.hpp"
#include "fits_fixture.hpp"
#include "master.hpp"
#include "test_util.hpp"

namespace {

using namespace objectica;

// An image held in memory, handed out by rows, counting how it is read.
class Memory_rows : public Row_source {
public:
    // An image of w by h pixels, all 0.
    Memory_rows(long w, long h) : w_(w), h_(h)
    {
        pixels.assign(static_cast<std::size_t>(w * h), 0.0f);
    }

    // The image's width in pixels.
    long
    width() const override
    {
        return w_;
    }

    // The image's height in pixels.
    long
    height() const override
    {
        return h_;
    }

    // Copies `count` rows starting at `first_row` into `out`, and remembers the
    // most rows ever asked for in 1 call.
    void
    read_rows(long first_row, long count, float *out) override
    {
        max_rows_asked = std::max(max_rows_asked, count);
        std::copy(pixels.begin() + first_row * w_,
            pixels.begin() + (first_row + count) * w_, out);
    }

    std::vector<float> pixels;
    long max_rows_asked = 0;

private:
    long w_;
    long h_;
};

// The rule of combine_pixel written the slow, obvious way.
double
reference_combine(std::vector<double> v, double sigma)
{
    const std::size_t n = v.size();
    if (n == 1) {
        return v[0];
    }
    if (n == 2) {
        return (v[0] + v[1]) / 2.0;
    }
    std::sort(v.begin(), v.end());
    const double median = n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0;
    if (n == 3) {
        return median;
    }
    std::vector<double> dev;
    for (double x : v) {
        dev.push_back(std::fabs(x - median));
    }
    std::sort(dev.begin(), dev.end());
    const double mad = n % 2 ? dev[n / 2] :
        (dev[n / 2 - 1] + dev[n / 2]) / 2.0;
    const double robust = std::max({1.4826 * mad, 1e-6,
        0.001 * std::fabs(median)});
    double sum = 0.0;
    int kept = 0;
    for (double x : v) {
        if (std::fabs(x - median) <= sigma * robust) {
            sum += x;
            ++kept;
        }
    }
    return sum / kept;
}

// A repeatable stream of numbers; no real randomness is needed.
struct Lcg {
    unsigned state = 12345u;

    // The next number of the stream, from 0 to 1.
    double
    next()
    {
        state = state * 1664525u + 1013904223u;
        return (state >> 8) / 16777216.0;    // 0 to 1
    }
};

// True when a and b differ by no more than tol.
bool
near(double a, double b, double tol)
{
    return std::fabs(a - b) <= tol;
}

}  // namespace

// Runs the master tests: combine_pixel against the reference, rejection,
// stacking by strips, flats, refusals, files read by rows, and input checks.
int
main()
{
    // ---- combine_pixel against the reference, for every count 1 to 40 ----
    Lcg rng;
    bool all_match = true;
    for (int count = 1; count <= 40; ++count) {
        for (int trial = 0; trial < 50; ++trial) {
            std::vector<double> v;
            for (int i = 0; i < count; ++i) {
                double x = 500.0 + 20.0 * (rng.next() - 0.5);
                if (rng.next() < 0.05) {
                    x += 3000.0 * rng.next();    // a cosmic ray hit
                }
                v.push_back(static_cast<float>(x));
            }
            std::vector<float> f(v.begin(), v.end());
            long rejected = 0;
            const double got =
                combine_pixel(f.data(), count, 3.0, rejected);
            if (!near(got, reference_combine(v, 3.0), 1e-3)) {
                all_match = false;
            }
        }
    }
    test::check(all_match,
        "combine_pixel equals the plain reference for 1 to 40 values");

    // ---- rejection does what it is for ----
    {
        float v[9] = {500, 501, 499, 502, 498, 500, 501, 499, 9000};
        long rejected = 0;
        const float got = combine_pixel(v, 9, 3.0, rejected);
        test::check(near(got, 500.0, 1e-4) && rejected == 1,
            "one cosmic ray among 9 is left out; the rest average to 500");
        float same[6] = {7, 7, 7, 7, 7, 7};
        rejected = 0;
        test::check(combine_pixel(same, 6, 3.0, rejected) == 7.0f &&
            rejected == 0, "identical values: nothing rejected");
        float tight[6] = {1000, 1000, 1000, 1000, 1000, 1002};
        rejected = 0;
        combine_pixel(tight, 6, 3.0, rejected);
        test::check_eq(rejected, 0L, "when most values agree exactly, a "
            "value 0.2% away is kept: the floor on the spread");
        float one[1] = {42};
        float two[2] = {10, 20};
        float three[3] = {10, 1000, 12};
        rejected = 0;
        test::check(combine_pixel(one, 1, 3.0, rejected) == 42.0f &&
            combine_pixel(two, 2, 3.0, rejected) == 15.0f &&
            combine_pixel(three, 3, 3.0, rejected) == 12.0f,
            "1 value, mean of 2, median of 3");
    }

    // ---- stacking: every pixel combined, with a buffer of 2 rows ----
    const long w = 7;
    const long h = 9;
    const int frames = 12;
    std::vector<Memory_rows> mem;
    for (int i = 0; i < frames; ++i) {
        mem.emplace_back(w, h);
        for (long p = 0; p < w * h; ++p) {
            mem.back().pixels[static_cast<std::size_t>(p)] =
                static_cast<float>(100 + p + (i % 5) - 2);
        }
    }
    mem[3].pixels[10] = 60000.0f;    // a hit in one frame
    std::vector<Row_source *> sources;
    for (Memory_rows &m : mem) {
        sources.push_back(&m);
    }
    Master_options opts;
    opts.buffer_bytes = static_cast<std::size_t>(frames) * 7 * 4 * 2;
    {
        const Master_result r = build_master(sources, opts, false);
        test::check_eq(r.frames, frames, "frame count");
        bool ok = true;
        for (long p = 0; p < w * h; ++p) {
            std::vector<double> v;
            for (int i = 0; i < frames; ++i) {
                v.push_back(mem[static_cast<std::size_t>(i)]
                    .pixels[static_cast<std::size_t>(p)]);
            }
            if (!near(r.image.pixels[static_cast<std::size_t>(p)],
                reference_combine(v, 3.0), 1e-3)) {
                ok = false;
            }
        }
        test::check(ok, "every pixel equals the reference combination");
        test::check(near(r.image.pixels[10], 110.0, 0.5),
            "the hit pixel comes out at its true level");
        test::check(r.rejected_values >= 1, "at least the hit was rejected");
        test::check_eq(mem[0].max_rows_asked, 2L,
            "rows were read 2 at a time, as the buffer limit requires");

        opts.threads = 1;
        const Master_result one = build_master(sources, opts, false);
        opts.threads = 5;
        const Master_result many = build_master(sources, opts, true);
        opts.threads = 0;
        test::check(one.image.pixels == many.image.pixels &&
            one.rejected_values == many.rejected_values,
            "1 thread and 5 threads, serial and parallel reading, agree");
    }

    // ---- flats: subtraction, then normalization per color ----
    {
        // 3 flats of one scene at brightness 1x, 2x and 3x, on a pedestal
        // of 500. Red is 400 per unit, greens 600, blue 300, with the
        // corner pixel vignetted to 80%.
        std::vector<Memory_rows> flats;
        const double unit[4] = {400, 600, 600, 300};
        for (int i = 0; i < 3; ++i) {
            flats.emplace_back(4, 4);
            for (long y = 0; y < 4; ++y) {
                for (long x = 0; x < 4; ++x) {
                    double v = unit[(y % 2) * 2 + (x % 2)] * (i + 1);
                    if (x == 0 && y == 0) {
                        v *= 0.8;
                    }
                    flats.back().pixels[static_cast<std::size_t>(y * 4 + x)] =
                        static_cast<float>(v + 500.0);
                }
            }
        }
        std::vector<Row_source *> fs;
        for (Memory_rows &m : flats) {
            fs.push_back(&m);
        }
        Image pedestal;
        pedestal.width = 4;
        pedestal.height = 4;
        pedestal.pixels.assign(16, 500.0f);
        Master_options fo;
        fo.subtract = &pedestal;
        fo.normalize = true;
        fo.flat_group = cfa_groups("RGGB");
        const Master_result r = build_master(fs, fo, false);
        // Red: 3 pixels at 1 and one at 0.8, mean 0.95.
        test::check(near(r.image.at(1, 0), 1.0, 1e-5) &&
            near(r.image.at(1, 1), 1.0, 1e-5),
            "green and blue come out at 1");
        test::check(near(r.image.at(2, 0), 1.0 / 0.95, 1e-5) &&
            near(r.image.at(0, 0), 0.8 / 0.95, 1e-5),
            "red keeps its vignetting, about its own mean of 1");
        test::check(r.frame_means.size() == 3 &&
            near(r.frame_means[2][0], 3 * 400 * 0.95, 1e-3) &&
            near(r.frame_means[2][1], 3 * 600, 1e-3),
            "each frame's means reflect its brightness, after subtraction");
        // Without subtraction the pedestal distorts the vignetting.
        fo.subtract = nullptr;
        const Master_result raw = build_master(fs, fo, false);
        test::check(raw.image.at(0, 0) > r.image.at(0, 0) + 0.01,
            "leaving the pedestal in makes the vignetted corner look "
            "brighter than it is");

        Image zero = pedestal;
        zero.pixels.assign(16, 5000.0f);
        fo.subtract = &zero;
        bool threw = false;
        try {
            build_master(fs, fo, false);
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, "a flat that goes negative after subtraction is "
            "refused");
    }

    // ---- refusals ----
    {
        bool threw = false;
        try {
            build_master({}, opts, false);
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, "no frames is refused");
        Memory_rows odd(w + 1, h);
        std::vector<Row_source *> mixed = sources;
        mixed.push_back(&odd);
        threw = false;
        try {
            build_master(mixed, opts, false);
        } catch (const std::runtime_error &e) {
            threw = std::string(e.what()).find("8 x 9") != std::string::npos;
        }
        test::check(threw, "a frame of another size is refused, naming it");
        Image wrong;
        wrong.width = 3;
        wrong.height = 3;
        wrong.pixels.assign(9, 0.0f);
        Master_options so = opts;
        so.subtract = &wrong;
        threw = false;
        try {
            build_master(sources, so, false);
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, "a subtract frame of another size is refused");
    }

    // ---- real files, read by rows ----
    {
        std::vector<std::string> paths;
        std::vector<Fits_rows *> open;
        std::vector<Row_source *> fs;
        for (int i = 0; i < 5; ++i) {
            const std::string p =
                test::temp_path("dark" + std::to_string(i) + ".fits");
            test::write_fits(p, 6, 5, USHORT_IMG, false, 1000.0 + i, {});
            paths.push_back(p);
            open.push_back(new Fits_rows(p));
            fs.push_back(open.back());
        }
        test::check(open[0]->width() == 6 && open[0]->height() == 5,
            "Fits_rows reports the size");
        float two_rows[12];
        open[2]->read_rows(3, 2, two_rows);
        test::check(two_rows[0] == 1002.0f + 300.0f &&
            two_rows[11] == 1002.0f + 400.0f + 5.0f,
            "read_rows returns the rows asked for");
        bool threw = false;
        try {
            open[2]->read_rows(4, 2, two_rows);
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, "rows beyond the image are refused");
        Master_options fo;
        fo.buffer_bytes = 5 * 6 * 4 * 2;
        const Master_result r =
            build_master(fs, fo, fits_reading_is_thread_safe());
        // Pixel (x, y) is base + 100 y + x with bases 1000 to 1004.
        test::check(near(r.image.at(4, 3), 1002.0 + 300.0 + 4.0, 1e-3),
            "5 files combine to their middle value");
        for (Fits_rows *f : open) {
            delete f;
        }
        for (const std::string &p : paths) {
            std::remove(p.c_str());
        }
    }

    // ---- input checks ----
    {
        Frame_meta dark;
        dark.frame_type = Frame_type::Dark;
        dark.instrument = "Camera A";
        dark.gain = 100;
        dark.offset = 50;
        dark.binning = 1;
        dark.exposure_s = 300.0;
        dark.ccd_temp_c = 0.0;
        std::vector<Frame_meta> metas(12, dark);
        std::vector<std::pair<long, long>> sizes(12, {100, 80});
        Input_check c = check_master_inputs(metas, sizes, Frame_type::Dark);
        test::check(c.errors.empty() && c.warnings.empty() && c.has_temp &&
            c.mean_temp_c == 0.0, "12 matching darks pass cleanly");

        metas[3].exposure_s = 300.004;
        test::check(check_master_inputs(metas, sizes, Frame_type::Dark)
            .errors.empty(), "exposures equal to a hundredth of a second "
            "count as equal");
        metas[3].exposure_s = 120.0;
        test::check(!check_master_inputs(metas, sizes, Frame_type::Dark)
            .errors.empty(), "mixed dark exposures are an error");
        test::check(check_master_inputs(metas, sizes, Frame_type::Bias)
            .errors.size() == 1, "darks offered as bias: one error, about "
            "the kind; bias frames need not share an exposure");
        metas[3].exposure_s = 300.0;

        metas[5].gain = 200;
        test::check(!check_master_inputs(metas, sizes, Frame_type::Dark)
            .errors.empty(), "mixed gain is an error");
        metas[5].gain = 100;
        sizes[7] = {100, 81};
        test::check(!check_master_inputs(metas, sizes, Frame_type::Dark)
            .errors.empty(), "mixed sizes are an error");
        sizes[7] = {100, 80};
        metas[8].instrument = "Camera B";
        test::check(!check_master_inputs(metas, sizes, Frame_type::Dark)
            .errors.empty(), "mixed cameras are an error");
        metas[8].instrument = "Camera A";

        metas[1].ccd_temp_c = 2.5;
        c = check_master_inputs(metas, sizes, Frame_type::Dark);
        test::check(c.errors.empty() && c.warnings.size() == 1,
            "a 2.5 degree spread is a warning, not an error");
        metas[1].ccd_temp_c = 0.0;

        metas.resize(4);
        sizes.resize(4);
        c = check_master_inputs(metas, sizes, Frame_type::Dark);
        test::check(c.errors.empty() && c.warnings.size() == 1,
            "4 frames: a warning about so few");
        test::check(!check_master_inputs({}, {}, Frame_type::Dark)
            .errors.empty(), "no frames is an error");
    }
    return test::test_result();
}
