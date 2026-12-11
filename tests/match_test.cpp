// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          match_test.cpp
// Purpose:       Tests the triangle matching of 2 lists of points.
// Created:       2026-12-11
// Last Modified: 2026-12-11
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

#include "match.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

const double k_rad = 3.14159265358979323846 / 180.0;

std::vector<Match_point>
scatter(std::mt19937 &rng, int count, double half_width)
{
    std::uniform_real_distribution<double> place(-half_width, half_width);
    std::vector<Match_point> out;
    for (int i = 0; i < count; ++i) {
        out.push_back({place(rng), place(rng)});
    }
    return out;
}

// The first list under a known transformation, each point jittered, with
// `extra` unrelated points mixed in.
std::vector<Match_point>
transformed(std::mt19937 &rng, const std::vector<Match_point> &first,
    const Similarity &t, double jitter, int extra, double half_width)
{
    std::normal_distribution<double> noise(0.0, jitter);
    const double c = t.scale * std::cos(t.rotation_deg * k_rad);
    const double s = t.scale * std::sin(t.rotation_deg * k_rad);
    std::vector<Match_point> out;
    for (const Match_point &p : first) {
        const double y = t.flipped ? -p.y : p.y;
        out.push_back({c * p.x - s * y + t.tx + noise(rng),
            s * p.x + c * y + t.ty + noise(rng)});
    }
    const std::vector<Match_point> more = scatter(rng, extra, half_width);
    for (const Match_point &p : more) {
        out.push_back({p.x + t.tx, p.y + t.ty});
    }
    std::shuffle(out.begin(), out.end(), rng);
    return out;
}

Match_options
options_for(double scale)
{
    Match_options o;
    o.scale_low = 0.97 * scale;
    o.scale_high = 1.03 * scale;
    o.min_side = 100.0 * scale;
    o.max_side = 1200.0 * scale;
    return o;
}

double
turn_between(double a, double b)
{
    double d = std::fmod(a - b, 360.0);
    if (d > 180.0) {
        d -= 360.0;
    } else if (d < -180.0) {
        d += 360.0;
    }
    return std::fabs(d);
}

void
test_recovers(bool flipped, double rotation, unsigned seed)
{
    std::mt19937 rng(seed);
    const std::vector<Match_point> first = scatter(rng, 40, 1000.0);
    Similarity truth;
    truth.scale = 1.2;
    truth.rotation_deg = rotation;
    truth.flipped = flipped;
    truth.tx = 350.0;
    truth.ty = -220.0;
    const std::vector<Match_point> second =
        transformed(rng, first, truth, 0.1, 60, 1300.0);
    const Match_result r = match_triangles(first, second, options_for(1.2));
    const std::string label = std::string(flipped ? "flipped" : "plain") +
        ", turned " + std::to_string(static_cast<int>(rotation));
    test::check(!r.candidates.empty(), label + ": a candidate");
    if (r.candidates.empty()) {
        return;
    }
    const Similarity &got = r.candidates[0];
    test::check(got.flipped == flipped, label + ": orientation");
    test::check(std::fabs(got.scale / 1.2 - 1.0) < 0.002, label + ": scale");
    test::check(turn_between(got.rotation_deg, rotation) < 0.1,
        label + ": rotation");
    test::check(std::hypot(got.tx - 350.0, got.ty + 220.0) < 3.0,
        label + ": shift");
    test::check(got.votes >= 100, label + ": many triangle pairs agree");
    test::check(r.candidates.size() < 2 ||
        r.candidates[1].votes * 5 < got.votes,
        label + ": the next best is far behind");
}

void
test_unrelated()
{
    std::mt19937 rng(77);
    const std::vector<Match_point> first = scatter(rng, 40, 1000.0);
    const std::vector<Match_point> second = scatter(rng, 100, 1500.0);
    const Match_result r = match_triangles(first, second, options_for(1.2));
    test::check(r.triangles_first > 1000 && r.triangles_second > 1000,
        "triangles were formed");
    test::check(r.candidates.empty() || r.candidates[0].votes < 20,
        "unrelated lists agree on nothing");
}

void
test_limits()
{
    std::mt19937 rng(5);
    const std::vector<Match_point> first = scatter(rng, 40, 1000.0);
    Similarity truth;
    truth.scale = 1.2;
    truth.rotation_deg = 15.0;
    const std::vector<Match_point> second =
        transformed(rng, first, truth, 0.1, 20, 1300.0);
    // The true scale is outside the range allowed.
    const Match_result off = match_triangles(first, second, options_for(1.4));
    test::check(off.candidates.empty() || off.candidates[0].votes < 20,
        "a scale outside the range finds nothing");
    // An orientation known beforehand rules the other out.
    Match_options wrong = options_for(1.2);
    wrong.flipped = true;
    const Match_result mirror = match_triangles(first, second, wrong);
    test::check(mirror.candidates.empty() || mirror.candidates[0].votes < 20,
        "the wrong orientation finds nothing");
    Match_options right = options_for(1.2);
    right.flipped = false;
    const Match_result same = match_triangles(first, second, right);
    test::check(!same.candidates.empty() && same.candidates[0].votes >= 100,
        "the right orientation finds it");

    const std::vector<Match_point> two(first.begin(), first.begin() + 2);
    test::check(match_triangles(two, second,
        options_for(1.2)).candidates.empty(), "2 points form no triangle");
    Match_options none;
    test::check(match_triangles(first, second, none).candidates.empty(),
        "no scale range, no match");
    // The same input gives the same answer.
    const Match_result again = match_triangles(first, second, right);
    test::check(again.candidates.size() == same.candidates.size() &&
        again.candidates[0].votes == same.candidates[0].votes &&
        again.candidates[0].tx == same.candidates[0].tx,
        "the result does not vary from run to run");
}

}  // namespace

int
main()
{
    test_recovers(false, 37.0, 1);
    test_recovers(true, 200.0, 2);
    test_recovers(false, 179.9, 3);
    test_recovers(true, -90.0, 4);
    test_unrelated();
    test_limits();
    return test::test_result();
}
