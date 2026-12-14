// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/find_test.cpp
// Purpose:       Tests source finding on synthetic frames: how many false
//                sources pure noise gives, whether stars of known position
//                and brightness are found and where, when 2 close stars
//                are told apart, and the edge, saturation and repair
//                flags.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "background.hpp"
#include "detection.hpp"
#include "find.hpp"
#include "synth_frame.hpp"
#include "test_util.hpp"

namespace {

using namespace objectica;

// Detection image (RGGB when the options ask for a mosaic, saturation at
// 65535), background, then find_sources: the sources of a synthetic frame, with
// an optional bad pixel map.
Find_result
find_in(const Image &frame, const synth::Options &o,
    const Find_options &options = {},
    const std::vector<std::uint8_t> *bad = nullptr)
{
    const auto layout = make_cfa_layout("RGGB", 0, 0, false, o.height);
    const Detection_image det = make_detection_image(frame,
        o.mosaic ? &*layout : nullptr, bad, 65535.0f);
    const Background bg = estimate_background(det.image, &det.flags, {});
    return find_sources(det, bg, options);
}

// 400 stars of one flux on a grid, each moved by up to a pixel so that
// they fall everywhere within a pixel and within a mosaic cell.
std::vector<synth::Star>
grid_of_stars(double flux)
{
    std::mt19937_64 rng(5);
    std::uniform_real_distribution<double> shift(-1.0, 1.0);
    std::vector<synth::Star> stars;
    for (int j = 0; j < 20; ++j) {
        for (int i = 0; i < 20; ++i) {
            synth::Star s;
            s.x = 60.0 + 100.0 * i + shift(rng);
            s.y = 60.0 + 100.0 * j + shift(rng);
            s.flux = flux;
            stars.push_back(s);
        }
    }
    return stars;
}

struct Match {
    int found = 0;          // stars with a source within 4 pixels
    double rms = 0.0;       // of the distance from the true position
    double worst = 0.0;
    double mean_snr = 0.0;
};

// Pairs each star with the first listed source within 4 pixels of it and gives
// the count, the rms and worst distance in pixels, and the mean significance of
// those sources.
Match
match(const Find_result &r, const std::vector<synth::Star> &stars)
{
    Match m;
    double sum_sq = 0.0;
    double sum_snr = 0.0;
    for (const synth::Star &s : stars) {
        for (const Candidate &c : r.sources) {
            const double d = std::hypot(c.x - s.x, c.y - s.y);
            if (d < 4.0) {
                ++m.found;
                sum_sq += d * d;
                sum_snr += c.snr;
                m.worst = std::max(m.worst, d);
                break;
            }
        }
    }
    if (m.found > 0) {
        m.rms = std::sqrt(sum_sq / m.found);
        m.mean_snr = sum_snr / m.found;
    }
    return m;
}

// Noise alone gives some sources at 4 times the noise and almost none at
// 5. The bounds are about 1.5 times what was measured over 4 seeds (66 to
// 78 at 4, 0 or 1 at 5, on 3.1 million detection pixels).
void
test_noise_alone()
{
    synth::Options o;
    o.width = 4096;
    o.height = 3072;
    const Image frame = synth::make_frame(o, {});
    const Find_result at4 = find_in(frame, o);
    test::check(at4.sources.size() <= 120, "noise: at most 120 false "
        "sources at 4 sigma, got " + std::to_string(at4.sources.size()));
    test::check(at4.sources.size() >= 20, "noise: some false sources at 4 "
        "sigma, or the threshold is not what it says, got " +
        std::to_string(at4.sources.size()));
    Find_options five;
    five.threshold = 5.0;
    const Find_result at5 = find_in(frame, o, five);
    test::check(at5.sources.size() <= 4, "noise: at most 4 false sources "
        "at 5 sigma, got " + std::to_string(at5.sources.size()));
    bool none_flagged = true;
    for (const Candidate &c : at4.sources) {
        none_flagged = none_flagged && (c.flags & k_src_saturated) == 0;
    }
    test::check(none_flagged, "noise: nothing flagged saturated");
}

// A sloped sky adds no sources.
void
test_sloped_sky()
{
    synth::Options o;
    o.width = 2048;
    o.height = 2048;
    o.sky_slope_x = 0.3;
    o.sky_slope_y = -0.2;
    const Find_result r = find_in(synth::make_frame(o, {}), o);
    test::check(r.sources.size() <= 50, "slope: no more false sources than "
        "noise gives on 1 million detection pixels, got " +
        std::to_string(r.sources.size()));
}

// Of 400 stars on a grid, at least 380 are found at about 6 times the noise and
// all at 12 and 100 times, with positions tightening to 0.15 pixel rms.
// Significance scales with flux, sources come brightest first with the position
// inside the box, and 1 thread gives the same list as all.
void
test_stars_are_found()
{
    synth::Options o;
    o.width = 2048;
    o.height = 2048;

    // About 6 times the noise after smoothing: nearly all found.
    const auto faint = grid_of_stars(6000.0);
    const Match mf = match(find_in(synth::make_frame(o, faint), o), faint);
    test::check(mf.found >= 380, "stars at 6 sigma: at least 380 of 400 "
        "found, got " + std::to_string(mf.found));

    // About 12 times: all found, within a pixel or so.
    const auto medium = grid_of_stars(12000.0);
    const Match mm = match(find_in(synth::make_frame(o, medium), o), medium);
    test::check_eq(mm.found, 400, "stars at 12 sigma: all found");
    test::check(mm.rms < 0.8, "stars at 12 sigma: positions within 0.8 "
        "pixel rms, got " + std::to_string(mm.rms));

    // About 100 times: the starting position is good to a small fraction
    // of a pixel wherever the star falls on the mosaic.
    const auto bright = grid_of_stars(1.0e5);
    const Find_result rb = find_in(synth::make_frame(o, bright), o);
    const Match mb = match(rb, bright);
    test::check_eq(mb.found, 400, "stars at 100 sigma: all found");
    test::check(mb.rms < 0.15, "stars at 100 sigma: positions within 0.15 "
        "pixel rms, got " + std::to_string(mb.rms));
    test::check(mb.worst < 0.4, "stars at 100 sigma: worst within 0.4 "
        "pixel, got " + std::to_string(mb.worst));

    // Significance follows flux.
    const double ratio = mb.mean_snr / mm.mean_snr;
    test::check(std::fabs(ratio - 1.0e5 / 12000.0) < 0.6,
        "significance scales with flux: ratio " + std::to_string(ratio) +
        " against 8.33");

    // The brightest come first, and the box contains the position.
    bool ordered = true;
    bool boxed = true;
    for (std::size_t i = 0; i < rb.sources.size(); ++i) {
        const Candidate &c = rb.sources[i];
        ordered = ordered && (i == 0 || rb.sources[i - 1].snr >= c.snr);
        boxed = boxed && c.x >= c.x_min - 0.5 && c.x <= c.x_max + 0.5 &&
            c.y >= c.y_min - 0.5 && c.y <= c.y_max + 0.5;
    }
    test::check(ordered, "sources are listed brightest first");
    test::check(boxed, "each source's box contains its position");

    // The same answer whatever the number of threads.
    Find_options one;
    one.threads = 1;
    const Find_result single = find_in(synth::make_frame(o, bright), o, one);
    bool same = single.sources.size() == rb.sources.size();
    for (std::size_t i = 0; same && i < rb.sources.size(); ++i) {
        same = single.sources[i].x == rb.sources[i].x &&
            single.sources[i].y == rb.sources[i].y &&
            single.sources[i].snr == rb.sources[i].snr;
    }
    test::check(same, "1 thread and all threads give the same list");
}

// On a monochrome frame all 400 bright stars are found, within 0.15 pixel rms.
void
test_monochrome()
{
    synth::Options o;
    o.width = 2048;
    o.height = 2048;
    o.mosaic = false;
    const auto stars = grid_of_stars(1.0e5);
    const Match m = match(find_in(synth::make_frame(o, stars), o), stars);
    test::check_eq(m.found, 400, "monochrome: all found");
    test::check(m.rms < 0.15, "monochrome: positions within 0.15 pixel "
        "rms, got " + std::to_string(m.rms));
}

// Counts, over 100 pairs at one separation and flux ratio, how many came
// out as 1 source, as 2, and how many had a source flagged blended.
struct Pair_count {
    int one = 0;
    int two = 0;
    int blended = 0;
};

// Finds sources in a frame of 100 pairs of stars, the first of flux 200000 and
// the second fainter by ratio, separation pixels away in a direction that turns
// from pair to pair. A source belongs to a pair when within separation + 12
// pixels of its first star.
Pair_count
pairs(double separation, double ratio)
{
    synth::Options o;
    o.width = 2048;
    o.height = 2048;
    std::vector<synth::Star> stars;
    for (int j = 0; j < 10; ++j) {
        for (int i = 0; i < 10; ++i) {
            const double angle = 0.6 * (i + 10 * j);
            synth::Star a;
            a.x = 100.3 + 190.0 * i;
            a.y = 100.7 + 190.0 * j;
            a.flux = 2.0e5;
            synth::Star b;
            b.x = a.x + separation * std::cos(angle);
            b.y = a.y + separation * std::sin(angle);
            b.flux = 2.0e5 / ratio;
            stars.push_back(a);
            stars.push_back(b);
        }
    }
    const Find_result r = find_in(synth::make_frame(o, stars), o);
    Pair_count count;
    for (std::size_t k = 0; k < stars.size(); k += 2) {
        int n = 0;
        bool blended = false;
        for (const Candidate &c : r.sources) {
            if (std::hypot(c.x - stars[k].x, c.y - stars[k].y) <
                separation + 12.0) {
                ++n;
                blended = blended || (c.flags & k_src_blended) != 0;
            }
        }
        count.one += n == 1;
        count.two += n == 2;
        count.blended += blended;
    }
    return count;
}

// The star width is 5.5 pixels. Equal stars 2 widths apart are 2 sources;
// under 1 width apart they are 1, for the fit to deal with. A companion 10
// times fainter needs about 3 widths. Stars far apart are not called
// blended because their outskirts meet.
void
test_close_pairs()
{
    const Pair_count merged = pairs(4.0, 1.0);
    test::check_eq(merged.one, 100, "equal pair 4 pixels apart: 1 source");

    const Pair_count split = pairs(11.0, 1.0);
    test::check_eq(split.two, 100, "equal pair 11 pixels apart: 2 sources");
    test::check_eq(split.blended, 100,
        "equal pair 11 pixels apart: flagged blended");

    const Pair_count faint = pairs(16.0, 10.0);
    test::check_eq(faint.two, 100,
        "pair of ratio 10, 16 pixels apart: 2 sources");

    const Pair_count apart = pairs(30.0, 1.0);
    test::check_eq(apart.two, 100, "equal pair 30 pixels apart: 2 sources");
    test::check(apart.blended <= 5, "equal pair 30 pixels apart: not "
        "flagged blended, got " + std::to_string(apart.blended));
}

// A star bright enough to saturate is 1 source, flagged, and the noise of
// its own light does not break it into several.
void
test_bright_and_saturated()
{
    synth::Options o;
    o.width = 2048;
    o.height = 2048;
    std::vector<synth::Star> stars;
    for (int j = 0; j < 5; ++j) {
        for (int i = 0; i < 5; ++i) {
            synth::Star s;
            s.x = 200.3 + 400.0 * i;
            s.y = 200.6 + 400.0 * j;
            s.flux = (i + j) % 2 == 0 ? 3.0e7 : 1.0e6;
            stars.push_back(s);
        }
    }
    Image frame = synth::make_frame(o, stars);
    for (float &v : frame.pixels) {
        v = std::min(v, 65535.0f);
    }
    const Find_result r = find_in(frame, o);
    int flag_wrong = 0;
    int not_single = 0;
    for (const synth::Star &s : stars) {
        int close = 0;
        for (const Candidate &c : r.sources) {
            const double d = std::hypot(c.x - s.x, c.y - s.y);
            if (d < 25.0) {
                ++close;
                const bool flagged = (c.flags & k_src_saturated) != 0;
                flag_wrong += flagged != (s.flux > 2.0e7);
            }
        }
        not_single += close != 1;
    }
    test::check_eq(not_single, 0, "each bright star is exactly 1 source");
    test::check_eq(flag_wrong, 0,
        "saturated stars are flagged and unsaturated ones are not");
}

// A star 2 pixels from the edge is flagged as on the edge, one with a bad green
// pixel inside it as bad and not as on the edge, and a clean isolated star has
// no flags.
void
test_edge_and_repair_flags()
{
    synth::Options o;
    o.width = 1024;
    o.height = 1024;
    std::vector<synth::Star> stars;
    synth::Star edge;
    edge.x = 2.0;
    edge.y = 500.0;
    edge.flux = 2.0e5;
    synth::Star repaired;
    repaired.x = 400.0;
    repaired.y = 400.0;
    repaired.flux = 2.0e5;
    synth::Star clean;
    clean.x = 700.0;
    clean.y = 700.0;
    clean.flux = 2.0e5;
    stars = {edge, repaired, clean};
    const Image frame = synth::make_frame(o, stars);
    std::vector<std::uint8_t> bad(frame.pixels.size(), 0);
    // A green pixel inside the second star.
    bad[static_cast<std::size_t>(400 * o.width + 401)] = 1;
    const Find_result r = find_in(frame, o, {}, &bad);
    int seen = 0;
    for (const Candidate &c : r.sources) {
        if (std::hypot(c.x - edge.x, c.y - edge.y) < 4.0) {
            ++seen;
            test::check((c.flags & k_src_edge) != 0,
                "a star on the edge is flagged");
        } else if (std::hypot(c.x - repaired.x, c.y - repaired.y) < 4.0) {
            ++seen;
            test::check((c.flags & k_src_bad) != 0,
                "a star with a repaired pixel is flagged");
            test::check((c.flags & k_src_edge) == 0,
                "a star in the interior is not flagged as on the edge");
        } else if (std::hypot(c.x - clean.x, c.y - clean.y) < 4.0) {
            ++seen;
            test::check_eq(static_cast<int>(c.flags), 0,
                "a clean isolated star has no flags");
        }
    }
    test::check_eq(seen, 3, "all 3 stars found");
}

// A background of another size than the detection image, and a grow threshold
// above the threshold, are refused.
void
test_refusals()
{
    synth::Options o;
    o.width = 256;
    o.height = 256;
    const Image frame = synth::make_frame(o, {});
    const auto layout = make_cfa_layout("RGGB", 0, 0, false, o.height);
    const Detection_image det =
        make_detection_image(frame, &*layout, nullptr, 65535.0f);
    const Background bg = estimate_background(det.image, &det.flags, {});

    bool threw = false;
    try {
        Background other = bg;
        other.width = 100;
        find_sources(det, other, {});
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a background of another size is refused");

    threw = false;
    try {
        Find_options bad;
        bad.grow_threshold = 6.0;
        find_sources(det, bg, bad);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a grow threshold above the threshold is refused");
}

}  // namespace

// Runs the source finding tests on synthetic frames. Takes no arguments.
int
main()
{
    test_noise_alone();
    test_sloped_sky();
    test_stars_are_found();
    test_monochrome();
    test_close_pairs();
    test_bright_and_saturated();
    test_edge_and_repair_flags();
    test_refusals();
    return test::test_result();
}
