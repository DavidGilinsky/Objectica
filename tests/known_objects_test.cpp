// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          known_objects_test.cpp
// Purpose:       Tests of known_objects.hpp with no data file: residuals
//                against hand-worked directions, each outcome of matching,
//                the track test against a planted wrong candidate, the
//                summaries against invented residuals of known clock
//                offset and known scatter (drawn from a fixed seed), and
//                predictions per frame against predict_precise called
//                directly through a stand-in ephemeris.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <vector>

#include "known_objects.hpp"
#include "stand_in_ephemeris.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// A source at that place in degrees, with the same uncertainty in arcseconds on
// both axes.
Known_source
source_at(double ra, double dec, double sigma)
{
    Known_source s;
    s.ra_deg = ra;
    s.dec_deg = dec;
    s.sigma_ra_arcsec = sigma;
    s.sigma_dec_arcsec = sigma;
    return s;
}

// True when a and b differ by no more than limit.
bool
near(double a, double b, double limit)
{
    return std::fabs(a - b) <= limit;
}

// Directions worked by hand. At declination 60 an arcsecond on the sky is
// 2 arcseconds of right ascension.
void
test_residual()
{
    const double arc = 1.0 / 3600.0;
    const Known_source east = source_at(10.0 + 2.0 * arc, 60.0, 0.1);
    Residual r = residual_of(10.0, 60.0, 90.0, east);
    test::check(near(r.ra_arcsec, 1.0, 1e-6) && near(r.dec_arcsec, 0.0, 1e-9),
        "1 arcsecond east at declination 60");
    test::check(near(r.along_arcsec, 1.0, 1e-6) &&
        near(r.across_arcsec, 0.0, 1e-6),
        "east is along for a motion at position angle 90");
    r = residual_of(10.0, 60.0, 0.0, east);
    test::check(near(r.along_arcsec, 0.0, 1e-6) &&
        near(r.across_arcsec, 1.0, 1e-6),
        "east is across (angle plus 90) for a motion due north");
    const Known_source north = source_at(10.0, 60.0 + arc, 0.1);
    r = residual_of(10.0, 60.0, 0.0, north);
    test::check(near(r.along_arcsec, 1.0, 1e-6) &&
        near(r.across_arcsec, 0.0, 1e-6), "north is along for due north");
    r = residual_of(10.0, 60.0, 90.0, north);
    test::check(near(r.across_arcsec, -1.0, 1e-6),
        "north is against across for a motion due east");
    r = residual_of(10.0, 60.0, 180.0, north);
    test::check(near(r.along_arcsec, -1.0, 1e-6),
        "north is behind for a motion due south");
    // Across 0 hours of right ascension.
    const Known_source wrapped = source_at(0.0001, 0.0, 0.1);
    r = residual_of(359.9999, 0.0, 90.0, wrapped);
    test::check(near(r.ra_arcsec, 0.72, 1e-6), "across 0 hours");
    // Unequal uncertainties go to the component they belong to.
    Known_source uneven = source_at(10.0, 60.0, 0.1);
    uneven.sigma_dec_arcsec = 0.4;
    r = residual_of(10.0, 60.0, 0.0, uneven);
    test::check(near(r.sigma_along_arcsec, 0.4, 1e-12) &&
        near(r.sigma_across_arcsec, 0.1, 1e-12),
        "the uncertainties follow the direction");
    r = residual_of(10.0, 60.0, 30.0, uneven);
    test::check(near(r.sigma_along_arcsec,
        std::sqrt(0.01 * 0.25 + 0.16 * 0.75), 1e-12),
        "the along uncertainty at 30 degrees");
}

// match_known finds the 1 source inside a circle of 2 arcseconds at least,
// widened by the source's and the orbit's uncertainty up to 6, with the
// separation taken as an arc on the sky and across 0 hours. 2 inside is
// crowded, a source on a star or blended is set aside, and one not measured
// cannot answer. A place beside the pole or not a number, and a radius of 0,
// are refused.
void
test_match()
{
    const double arc = 1.0 / 3600.0;
    const Match_options options;
    std::vector<Known_source> field = {
        source_at(20.0, 30.0 + 40.0 * arc, 0.05),
        source_at(20.0, 30.0 + 1.0 * arc, 0.05),
        source_at(20.0, 30.0 - 90.0 * arc, 0.05),
    };
    Known_match m = match_known(20.0, 30.0, 0.0, field, options);
    test::check(m.status == Match_status::Found && m.row == 1 &&
        m.inside == 1, "the 1 source inside is found");
    test::check(near(m.separation_arcsec, 1.0, 1e-6) &&
        near(m.residual.along_arcsec, 1.0, 1e-6), "its residual");
    m = match_known(20.0, 30.0 + 10.0 * arc, 0.0, field, options);
    test::check(m.status == Match_status::NotFound && m.row == -1 &&
        m.inside == 0, "nothing inside");
    // Just inside and just outside the least radius of 2 arcseconds.
    m = match_known(20.0, 30.0 - 0.99 * arc, 0.0, field, options);
    test::check(m.status == Match_status::Found, "1.99 arcseconds is in");
    m = match_known(20.0, 30.0 - 1.01 * arc, 0.0, field, options);
    test::check(m.status == Match_status::NotFound,
        "2.01 arcseconds is out");
    // A poorly measured source is looked for further out: 3 sigma of 1.5.
    std::vector<Known_source> faint = {
        source_at(20.0, 30.0 + 4.0 * arc, 1.5)};
    m = match_known(20.0, 30.0, 0.0, faint, options);
    test::check(m.status == Match_status::Found,
        "a source with 1.5 arcsecond uncertainty answers at 4");
    faint[0].sigma_ra_arcsec = 0.1;
    faint[0].sigma_dec_arcsec = 0.1;
    m = match_known(20.0, 30.0, 0.0, faint, options);
    test::check(m.status == Match_status::NotFound,
        "and does not with 0.1");
    Match_options wide = options;
    wide.prediction_sigma_arcsec = 2.0;
    m = match_known(20.0, 30.0, 0.0, faint, wide);
    test::check(m.status == Match_status::Found,
        "a poorly known orbit widens the circle");
    // However uncertain a source claims to be, it does not answer from
    // beyond the largest radius of 6 arcseconds.
    std::vector<Known_source> wild = {
        source_at(20.0, 30.0 + 7.0 * arc, 500.0)};
    m = match_known(20.0, 30.0, 0.0, wild, options);
    test::check(m.status == Match_status::NotFound,
        "a source claiming 500 arcseconds does not answer from 7");
    wild[0].dec_deg = 30.0 + 5.0 * arc;
    m = match_known(20.0, 30.0, 0.0, wild, options);
    test::check(m.status == Match_status::Found, "and does from 5");
    // 2 inside: the nearest is named and the match is crowded.
    field.push_back(source_at(20.0 + 0.5 * arc, 30.0 + 0.6 * arc, 0.05));
    m = match_known(20.0, 30.0, 0.0, field, options);
    test::check(m.status == Match_status::Crowded && m.inside == 2 &&
        m.row == 3, "2 inside is crowded, and the nearest is named");
    field.pop_back();
    field[1].on_star = true;
    m = match_known(20.0, 30.0, 0.0, field, options);
    test::check(m.status == Match_status::OnStar && m.row == 1,
        "a source with a reference star on it is set aside");
    field[1].on_star = false;
    field[1].spoiled = true;
    m = match_known(20.0, 30.0, 0.0, field, options);
    test::check(m.status == Match_status::Spoiled,
        "a blended source is set aside");
    field[1].spoiled = false;
    field[1].ra_deg = std::nan("");
    m = match_known(20.0, 30.0, 0.0, field, options);
    test::check(m.status == Match_status::NotFound,
        "a source that was not measured cannot answer");
    // At declination 60 a step of 3 arcseconds in right ascension is 1.5
    // on the sky, inside the circle; taken without the cosine it would
    // be outside.
    std::vector<Known_source> high = {
        source_at(20.0 + 3.0 * arc, 60.0, 0.05)};
    m = match_known(20.0, 60.0, 0.0, high, options);
    test::check(m.status == Match_status::Found &&
        near(m.separation_arcsec, 1.5, 1e-6),
        "the separation is an arc on the sky");
    // Across 0 hours.
    std::vector<Known_source> edge = {source_at(0.0001, 5.0, 0.05)};
    m = match_known(359.9999, 5.0, 0.0, edge, options);
    test::check(m.status == Match_status::Found, "found across 0 hours");

    bool refused = false;
    try {
        match_known(20.0, 89.99, 0.0, field, options);
    } catch (const std::domain_error &) {
        refused = true;
    }
    test::check(refused, "a place beside the pole is refused");
    refused = false;
    try {
        match_known(std::nan(""), 10.0, 0.0, field, options);
    } catch (const std::domain_error &) {
        refused = true;
    }
    test::check(refused, "a place that is not a number is refused");
    refused = false;
    Match_options bad = options;
    bad.least_radius_arcsec = 0.0;
    try {
        match_known(20.0, 30.0, 0.0, field, bad);
    } catch (const std::domain_error &) {
        refused = true;
    }
    test::check(refused, "a radius of 0 is refused");
}

// A measurement at that many minutes of an object moving at rate arcseconds a
// minute toward position angle pa_deg, with residuals ra and dec in arcseconds,
// their parts along and across the motion, and sigma on both axes.
Known_measurement
measurement(double minutes, double rate, double ra, double dec, double sigma,
    double pa_deg)
{
    Known_measurement m;
    m.minutes = minutes;
    m.rate_arcsec_per_min = rate;
    Known_source s;
    s.sigma_ra_arcsec = sigma;
    s.sigma_dec_arcsec = sigma;
    m.residual = residual_of(0.0, 0.0, pa_deg, s);
    m.residual.ra_arcsec = ra;
    m.residual.dec_arcsec = dec;
    const double sn = std::sin(pa_deg * test::k_deg);
    const double cs = std::cos(pa_deg * test::k_deg);
    m.residual.along_arcsec = ra * sn + dec * cs;
    m.residual.across_arcsec = ra * cs - dec * sn;
    return m;
}

// By hand: 1000 sources on a frame 1000 by 500 pixels at 2 arcseconds a
// pixel, which is 2 million square arcseconds; a circle of 2 arcseconds
// has 4 pi of them, so 1000 * 4 pi / 2e6 = 0.0062832.
void
test_chance()
{
    test::check(near(chance_sources(1000, 1000, 500, 2.0, 2.0),
        0.00628318530718, 1e-12), "sources chance puts in a circle");
    test::check(near(chance_sources(1000, 1000, 500, 1.0, 2.0),
        4.0 * 0.00628318530718, 1e-12), "the area goes as the scale squared");
    test::check(near(chance_sources(1000, 1000, 500, 2.0, 4.0),
        4.0 * 0.00628318530718, 1e-12), "and the circle as its radius squared");
    test::check(chance_sources(0, 10, 10, 1.0, 2.0) == 0.0, "no sources");
    bool refused = false;
    try {
        chance_sources(10, 0, 10, 1.0, 2.0);
    } catch (const std::domain_error &) {
        refused = true;
    }
    test::check(refused, "a frame with no area is refused");
}

// judge_track drops nothing from a track of 10 that agree, drops the 1
// candidate planted 1.5 arcseconds off, and leaves a track whole when all share
// an offset. A disagreement under the floor of 0.5 arcsecond drops nothing
// however small the claims, and a track of 2 is not judged (-1) with both kept.
void
test_track()
{
    std::mt19937 rng(20261212);
    std::normal_distribution<double> noise(0.0, 0.05);
    std::vector<Known_measurement> track;
    for (int i = 0; i < 10; ++i) {
        track.push_back(measurement(5.0 * i, 0.5, 0.2 + noise(rng),
            -0.1 + noise(rng), 0.05, 70.0));
    }
    std::vector<Known_measurement> clean = track;
    test::check_eq(judge_track(clean, Track_options()), 0,
        "an honest track loses nothing");
    // A wrong candidate 1.5 arcseconds off in declination alone.
    track[4].residual.dec_arcsec += 1.5;
    test::check_eq(judge_track(track, Track_options()), 1,
        "1 candidate is dropped");
    bool only_fourth = !track[4].kept;
    for (int i = 0; i < 10; ++i) {
        only_fourth = only_fourth && (i == 4 || track[i].kept);
    }
    test::check(only_fourth, "and it is the planted one");
    // A shared offset is not a disagreement: every residual 3 arcseconds
    // out leaves the track whole.
    std::vector<Known_measurement> offset = clean;
    for (Known_measurement &m : offset) {
        m.residual.ra_arcsec += 3.0;
    }
    test::check_eq(judge_track(offset, Track_options()), 0,
        "a shared offset drops nothing");
    // Under the floor nothing is dropped however small the claims.
    std::vector<Known_measurement> tight = clean;
    for (Known_measurement &m : tight) {
        m.residual.sigma_ra_arcsec = 0.001;
        m.residual.sigma_dec_arcsec = 0.001;
    }
    tight[2].residual.ra_arcsec += 0.3;
    test::check_eq(judge_track(tight, Track_options()), 0,
        "0.3 arcsecond is under the floor of 0.5");
    tight[2].residual.ra_arcsec += 0.5;
    test::check_eq(judge_track(tight, Track_options()), 1,
        "0.8 arcsecond is over it");
    std::vector<Known_measurement> two(clean.begin(), clean.begin() + 2);
    two[1].residual.ra_arcsec += 5.0;
    test::check_eq(judge_track(two, Track_options()), -1,
        "2 candidates are not judged");
    test::check(two[0].kept && two[1].kept, "and both are kept");
}

// Invented nights: every object has its own orbit error (a constant
// offset), every measurement its own noise, and the clock is late by a
// known amount, which moves each object along its motion by its rate.
void
test_summary()
{
    std::mt19937 rng(7);
    const double clock = 4.0;           // seconds
    const double true_sigma = 0.08;     // arcseconds
    for (int claims = 0; claims < 2; ++claims) {
        // The claimed uncertainty is right, then half the truth.
        const double claimed = claims == 0 ? true_sigma : 0.5 * true_sigma;
        std::normal_distribution<double> noise(0.0, true_sigma);
        std::normal_distribution<double> orbit(0.0, 0.03);
        std::vector<std::vector<Known_measurement>> tracks;
        for (int k = 0; k < 40; ++k) {
            const double rate = 0.3 + 0.25 * k;         // per minute
            const double pa = 17.0 * k;
            const double sn = std::sin(pa * test::k_deg);
            const double cs = std::cos(pa * test::k_deg);
            const double along = clock * rate / 60.0;
            const double off_ra = orbit(rng);
            const double off_dec = orbit(rng);
            std::vector<Known_measurement> track;
            for (int i = 0; i < 12; ++i) {
                track.push_back(measurement(3.0 * i, rate,
                    along * sn + off_ra + noise(rng),
                    along * cs + off_dec + noise(rng), claimed, pa));
            }
            tracks.push_back(track);
        }
        const Night_summary night = summarize_night(tracks, 0.03);
        std::printf("claims %s: ratio %.3f over %d, floor %.4f, clock "
            "%.3f +/- %.3f s\n", claims == 0 ? "right" : "halved",
            night.ratio, night.freedom, night.implied_floor_arcsec,
            night.clock_s, night.sigma_clock_s);
        test::check_eq(night.objects, 40, "40 objects");
        test::check_eq(night.measurements, 480, "480 measurements");
        test::check_eq(night.freedom, 880, "2 (12 - 1) per object");
        // The clock comes back within 3 of its own uncertainties.
        test::check(std::fabs(night.clock_s - clock) <
            3.0 * night.sigma_clock_s, "the clock offset is recovered");
        test::check(night.sigma_clock_s < 0.5,
            "and is known to under half a second");
        if (claims == 0) {
            // 880 degrees of freedom put the ratio within 0.024 of 1 at 1
            // standard deviation; 0.08 is over 3 of them.
            test::check(near(night.ratio, 1.0, 0.08),
                "right claims give a ratio of 1");
            test::check(night.implied_floor_arcsec < 0.03,
                "and next to no floor");
        } else {
            test::check(near(night.ratio, 2.0, 0.16),
                "claims of half the truth give a ratio of 2");
            // The floor that makes up the difference: sqrt(0.08^2 -
            // 0.04^2) = 0.0693.
            test::check(near(night.implied_floor_arcsec, 0.0693, 0.008),
                "and the floor that makes up the difference");
        }
    }
    // 1 object, worked by hand: residuals +0.3 and +0.5 along a motion due
    // east of 6 arcseconds per minute, equal weights. Mean 0.4, which the
    // object covers in 4 seconds.
    std::vector<Known_measurement> pair = {
        measurement(0.0, 6.0, 0.3, 0.0, 0.1, 90.0),
        measurement(10.0, 6.0, 0.5, 0.0, 0.1, 90.0)};
    const Object_summary one = summarize_object(pair, 0.0);
    test::check_eq(one.count, 2, "2 measurements");
    test::check(near(one.mean_along_arcsec, 0.4, 1e-12) &&
        near(one.mean_across_arcsec, 0.0, 1e-12), "mean along 0.4");
    test::check(near(one.clock_s, 4.0, 1e-9), "a clock offset of 4 s");
    test::check(near(one.sigma_clock_s, 0.1 / std::sqrt(2.0) / 0.1, 1e-9),
        "its uncertainty: 0.0707 arcsecond at 0.1 arcsecond per second");
    test::check(near(one.scatter_ra_arcsec, std::sqrt(0.02), 1e-12),
        "scatter about the mean");
    test::check(near(one.chi2, 2.0, 1e-9) && one.freedom == 2, "chi2");
    // The prediction's own uncertainty widens the clock's.
    const Object_summary wider = summarize_object(pair, 0.2);
    test::check(near(wider.sigma_clock_s,
        std::hypot(0.1 / std::sqrt(2.0), 0.2) / 0.1, 1e-9),
        "the orbit's uncertainty is added to the clock's");
    // A dropped measurement is left out.
    pair[1].kept = false;
    const Object_summary alone = summarize_object(pair, 0.0);
    test::check(alone.count == 1 && near(alone.mean_along_arcsec, 0.3,
        1e-12) && std::isnan(alone.scatter_ra_arcsec),
        "a dropped measurement is left out");
    // A dropped measurement far from the rest changes neither the scatter
    // nor chi2.
    std::vector<Known_measurement> three = {
        measurement(0.0, 6.0, 0.3, 0.1, 0.1, 90.0),
        measurement(10.0, 6.0, 0.5, -0.1, 0.1, 90.0),
        measurement(20.0, 6.0, 9.0, 9.0, 0.1, 90.0)};
    three[2].kept = false;
    const Object_summary kept_two = summarize_object(three, 0.0);
    test::check(kept_two.count == 2 && kept_two.freedom == 2 &&
        near(kept_two.scatter_ra_arcsec, std::sqrt(0.02), 1e-12) &&
        near(kept_two.scatter_dec_arcsec, std::sqrt(0.02), 1e-12) &&
        near(kept_two.chi2, 4.0, 1e-9),
        "a dropped measurement is left out of the scatter and chi2");
    const Night_summary night_two = summarize_night({three}, 0.0);
    test::check(night_two.measurements == 2 &&
        near(night_two.ratio, std::sqrt(2.0), 1e-9),
        "and out of the night's ratio");
    // The sign: the object ahead of its prediction means a late clock,
    // behind means an early one.
    std::vector<Known_measurement> behind = {
        measurement(0.0, 6.0, -0.2, 0.0, 0.1, 90.0)};
    test::check(summarize_object(behind, 0.0).clock_s < 0.0,
        "an object behind its prediction gives a negative offset");
    // 2 objects moving the same way at 6 arcseconds per minute, one 0.5
    // ahead and one 0.5 behind: no clock offset explains both. Each mean
    // is good to 0.1 / sqrt(2), so the offset alone would claim 0.5 s;
    // the disagreement (chi2 of 2 * (0.5 / 0.0707)^2 over 1 degree of
    // freedom, root 10) widens it to 5 s.
    const std::vector<std::vector<Known_measurement>> split = {
        {measurement(0.0, 6.0, 0.5, 0.0, 0.1, 90.0),
            measurement(10.0, 6.0, 0.5, 0.0, 0.1, 90.0)},
        {measurement(0.0, 6.0, -0.5, 0.0, 0.1, 90.0),
            measurement(10.0, 6.0, -0.5, 0.0, 0.1, 90.0)}};
    const Night_summary torn = summarize_night(split, 0.0);
    test::check(near(torn.clock_s, 0.0, 1e-9) &&
        near(torn.clock_disagreement, 10.0, 1e-6) &&
        near(torn.sigma_clock_s, 5.0, 1e-6),
        "objects that disagree widen the clock's uncertainty");
    // The same 2 agreeing leave it alone.
    const std::vector<std::vector<Known_measurement>> agreed = {
        split[0], split[0]};
    const Night_summary whole = summarize_night(agreed, 0.0);
    test::check(near(whole.clock_s, 5.0, 1e-9) &&
        near(whole.clock_disagreement, 0.0, 1e-6) &&
        near(whole.sigma_clock_s, 0.5, 1e-6),
        "and objects that agree do not");
    test::check(std::isnan(summarize_night({split[0]}, 0.0)
        .clock_disagreement), "1 object cannot disagree");
    const Night_summary none = summarize_night({}, 0.1);
    test::check(none.objects == 0 && std::isnan(none.ratio) &&
        std::isnan(none.clock_s), "an empty night");
}

// predict_for_frames gives a prediction for each of 3 frames given out of
// order, within 1e-6 arcsecond and 1e-6 arcsecond a minute of predict_precise
// and sky_motion from the epoch each time. Lists of unequal length are refused,
// and a frame outside the ephemeris is marked not done while the others are
// done.
void
test_predictions()
{
    const test::Stand_in world;
    const Leap_table leap = Leap_table::built_in();
    Geodetic site;
    site.east_longitude = -111.0 * test::k_deg;
    site.latitude = 32.0 * test::k_deg;
    site.height_m = 900.0;
    const Elements el = test::make_elements(2.7655, 0.0797, 10.59, 80.25,
        73.29, 274.42, 2461200.5);
    // 3 frames, deliberately out of order.
    const char *k_times[] = {"2026-06-20T06:00:00", "2026-06-20T04:00:00",
        "2026-06-20T05:00:00"};
    std::vector<Precise_observer> now;
    std::vector<Precise_observer> later;
    for (const char *text : k_times) {
        Utc_time utc = *parse_utc(text);
        now.push_back(precise_observer(world, utc, &site, leap,
            Earth_orientation()));
        utc.ns += 600LL * 1000000000LL;
        later.push_back(precise_observer(world, utc, &site, leap,
            Earth_orientation()));
    }
    const std::vector<Known_prediction> got =
        predict_for_frames(world, el, 10.0, 0.15, now, later, 10.0);
    test::check_eq(static_cast<int>(got.size()), 3, "a prediction a frame");
    const Orbit_start start = orbit_start(world, el);
    double worst = 0.0;
    double worst_rate = 0.0;
    for (std::size_t i = 0; i < now.size(); ++i) {
        const Sky_prediction direct =
            predict_precise(world, start, now[i], 10.0, 0.15);
        const Sky_prediction next =
            predict_precise(world, start, later[i], 10.0, 0.15);
        double rate = 0.0;
        double pa = 0.0;
        sky_motion(direct, next, 10.0, rate, pa);
        test::check(got[i].done, "done");
        worst = std::max(worst, 3600.0 * sky_separation_deg(direct.ra_deg,
            direct.dec_deg, got[i].at.ra_deg, got[i].at.dec_deg));
        worst_rate = std::max(worst_rate,
            std::fabs(rate - got[i].rate_arcsec_per_min));
        test::check(near(pa, got[i].pa_deg, 1e-3), "the motion's direction");
    }
    std::printf("stepped from frame to frame against carried from the "
        "epoch each time: %.2e arcsec, rate %.2e arcsec/min\n", worst,
        worst_rate);
    // Measured 2026-12-12: see the printed line. The stand-in's steps
    // differ when a span is cut in 2, so the 2 routes agree to its
    // integration error and not to the last bit.
    test::check(worst < 1e-6, "the same place by either route");
    test::check(worst_rate < 1e-6, "the same rate by either route");
    // The later frame is further along the motion.
    test::check(got[0].at.ra_deg != got[1].at.ra_deg, "the object moves");

    bool refused = false;
    try {
        later.pop_back();
        predict_for_frames(world, el, 10.0, 0.15, now, later, 10.0);
    } catch (const std::invalid_argument &) {
        refused = true;
    }
    test::check(refused, "unequal lists are refused");
    // A frame outside the ephemeris is marked and the rest go on.
    later.push_back(later.back());
    std::vector<Precise_observer> broken = now;
    broken[1].t = 1.0e9;
    const std::vector<Known_prediction> part =
        predict_for_frames(world, el, 10.0, 0.15, broken, later, 10.0);
    test::check(part[0].done && !part[1].done && part[2].done,
        "a frame out of reach is marked and the others are done");
}

}  // namespace

// Runs the tests of residuals, matching, chance, tracks, summaries and
// predictions, with a stand-in ephemeris. Takes no arguments.
int
main()
{
    test_residual();
    test_match();
    test_chance();
    test_track();
    test_summary();
    test_predictions();
    return test::test_result();
}
