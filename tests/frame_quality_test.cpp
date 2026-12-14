// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          frame_quality_test.cpp
// Purpose:       Tests of the frame quality judgment: a frame whose stars
//                are doubled is told from one whose stars are not.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cmath>
#include <random>
#include <string>
#include <vector>

#include "frame_quality.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// `count` sources scattered over a frame 6000 by 4000, with fluxes over a
// range of 1000.
std::vector<Source>
scattered(unsigned seed, int count)
{
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::vector<Source> sources;
    for (int i = 0; i < count; ++i) {
        Source s;
        s.x = 6000.0 * unit(rng);
        s.y = 4000.0 * unit(rng);
        s.sigma_x = 0.05;
        s.sigma_y = 0.05;
        s.flux = 1000.0 * std::pow(10.0, 3.0 * unit(rng));
        sources.push_back(s);
    }
    return sources;
}

// Every source again, `dx` and `dy` away and `share` as bright, each
// placed with 0.3 pixel of error, and both marked blended as source
// finding marks them.
std::vector<Source>
doubled(std::vector<Source> sources, unsigned seed, double dx, double dy,
    double share)
{
    std::mt19937 rng(seed);
    std::normal_distribution<double> normal(0.0, 0.3);
    const std::size_t count = sources.size();
    for (std::size_t i = 0; i < count; ++i) {
        Source copy = sources[i];
        copy.x += dx + normal(rng);
        copy.y += dy + normal(rng);
        copy.flux *= share;
        copy.flags |= k_src_blended;
        sources[i].flags |= k_src_blended;
        sources.push_back(copy);
    }
    return sources;
}

// 5000 scattered sources are judged and not doubled, with few of the 400 looked
// at sharing a step by chance.
void
test_clean()
{
    const Frame_quality got =
        judge_frame(scattered(1, 5000), Quality_options());
    test::check(got.judged && !got.doubled && got.verdict.empty(),
        "scattered sources are not doubled");
    test::check(got.looked_at == 400 && got.with_partner < 12,
        "few of them share a step by chance, got " +
        std::to_string(got.with_partner));
}

// A frame with every source doubled is recognized and its step found within 0.3
// pixel: equal images, a second image a tenth as bright in the other direction
// (the step given one way round), and a step along x. A step of 400 pixels is
// past the default reach and within a reach of 500.
void
test_doubled()
{
    // Equal images 47 pixels apart.
    Frame_quality got = judge_frame(doubled(scattered(2, 4000), 3, 10.4,
        46.0, 1.0), Quality_options());
    test::check(got.judged && got.doubled, "2 equal images: doubled");
    test::check(std::fabs(got.step_x - 10.4) < 0.3 &&
        std::fabs(got.step_y - 46.0) < 0.3, "the step is found, got " +
        std::to_string(got.step_x) + ", " + std::to_string(got.step_y));
    test::check(got.with_partner > 350,
        "nearly every bright source has its partner, got " +
        std::to_string(got.with_partner));
    test::check(got.verdict.find("doubled") != std::string::npos &&
        got.verdict.find("47.") != std::string::npos,
        "the verdict says so: " + got.verdict);

    // The second image a tenth as bright, 140 pixels away the other way.
    got = judge_frame(doubled(scattered(4, 4000), 5, -8.0, -139.5, 0.1),
        Quality_options());
    test::check(got.doubled && std::fabs(got.step_x - 8.0) < 0.3 &&
        std::fabs(got.step_y - 139.5) < 0.3,
        "a fainter second image is found, and the step is given one way "
        "round, got " + std::to_string(got.step_x) + ", " +
        std::to_string(got.step_y));

    // A step along x alone, and one too long to look for.
    got = judge_frame(doubled(scattered(6, 3000), 7, 30.0, 0.0, 0.8),
        Quality_options());
    test::check(got.doubled && std::fabs(got.step_x - 30.0) < 0.3 &&
        std::fabs(got.step_y) < 0.3, "a step along x");
    got = judge_frame(doubled(scattered(8, 3000), 9, 400.0, 0.0, 1.0),
        Quality_options());
    test::check(!got.doubled, "400 pixels is past the reach");
    Quality_options far;
    far.reach = 500.0;
    got = judge_frame(doubled(scattered(8, 3000), 9, 400.0, 0.0, 1.0), far);
    test::check(got.doubled, "and within a longer one");
}

// Only some of the stars doubled, as a wide pair or a ghost would be, and
// too few sources to tell.
void
test_edges()
{
    std::vector<Source> some = scattered(10, 4000);
    const std::vector<Source> few_pairs =
        doubled(std::vector<Source>(some.begin(), some.begin() + 150), 11,
        20.0, 20.0, 1.0);
    some.insert(some.end(), few_pairs.begin() + 150, few_pairs.end());
    Frame_quality got = judge_frame(some, Quality_options());
    test::check(got.judged && !got.doubled,
        "150 of 4000 sources with a partner is not a doubled frame, got " +
        std::to_string(got.with_partner) + " of " +
        std::to_string(got.looked_at));

    got = judge_frame(doubled(scattered(12, 8), 13, 10.0, 10.0, 1.0),
        Quality_options());
    test::check(!got.judged && !got.doubled && got.verdict.empty(),
        "16 sources are too few to judge");
    got = judge_frame({}, Quality_options());
    test::check(!got.judged && !got.doubled, "no sources");

    // Sources with no position take no part.
    std::vector<Source> unmeasured = doubled(scattered(14, 3000), 15, 12.0,
        30.0, 1.0);
    for (Source &s : unmeasured) {
        s.flags |= k_src_not_measured;
    }
    got = judge_frame(unmeasured, Quality_options());
    test::check(!got.judged, "sources that were not measured are not "
        "looked at");
}

}  // namespace

// Runs the frame quality tests on invented source lists. Takes no arguments.
int
main()
{
    test_clean();
    test_doubled();
    test_edges();
    return test::test_result();
}
