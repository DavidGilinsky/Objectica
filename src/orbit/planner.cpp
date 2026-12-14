// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/orbit/planner.cpp
// Purpose:       Altitudes, the dark hours of a night, and the catalogued
//                objects a site can observe in them. See planner.hpp.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "planner.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>

#include "parallel.hpp"
#include "two_body.hpp"

namespace objectica {

namespace {

constexpr double k_deg = 3.14159265358979323846 / 180.0;

// v scaled to length 1. A vector of length 0 is not checked for.
Vec3
unit(const Vec3 &v)
{
    const double n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return {v[0] / n, v[1] / n, v[2] / n};
}

// The scalar product of a and b.
double
dot(const Vec3 &a, const Vec3 &b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// The unit vector toward a right ascension and declination in degrees.
Vec3
direction(double ra_deg, double dec_deg)
{
    const double c = std::cos(dec_deg * k_deg);
    return {c * std::cos(ra_deg * k_deg), c * std::sin(ra_deg * k_deg),
        std::sin(dec_deg * k_deg)};
}

// The altitude in degrees of the unit vector `toward` above the horizon whose
// zenith is the unit vector `zenith`.
double
altitude_of(const Vec3 &zenith, const Vec3 &toward)
{
    return std::asin(std::max(-1.0, std::min(1.0, dot(zenith, toward)))) /
        k_deg;
}

// The Sun's direction from the site.
Vec3
sun_direction(const Geodetic &site, Utc_time utc, const Leap_table &leap)
{
    const Observer here = approximate_observer(utc, &site, leap);
    return unit({-here.heliocentric_au[0], -here.heliocentric_au[1],
        -here.heliocentric_au[2]});
}

}  // namespace

// The unit vector from the site to the place 1000 m above it, with UT1 - UTC
// and the pole taken as 0.
Vec3
zenith_of(const Geodetic &site, Utc_time utc, const Leap_table &leap_seconds)
{
    // The normal to the ellipsoid: where the site goes when it is raised.
    Geodetic higher = site;
    higher.height_m += 1000.0;
    const Earth_orientation none;
    const Vec3 a = site_in_gcrs(site, utc, leap_seconds, none).gcrs_m;
    const Vec3 b = site_in_gcrs(higher, utc, leap_seconds, none).gcrs_m;
    return unit({b[0] - a[0], b[1] - a[1], b[2] - a[2]});
}

// The altitude in degrees of a right ascension and declination, in degrees,
// from the site at `utc`.
double
altitude_deg(const Geodetic &site, Utc_time utc, double ra_deg,
    double dec_deg, const Leap_table &leap_seconds)
{
    return altitude_of(zenith_of(site, utc, leap_seconds),
        direction(ra_deg, dec_deg));
}

// The Sun's altitude in degrees from the site at `utc`.
double
sun_altitude_deg(const Geodetic &site, Utc_time utc,
    const Leap_table &leap_seconds)
{
    return altitude_of(zenith_of(site, utc, leap_seconds),
        sun_direction(site, utc, leap_seconds));
}

// The Moon's place, distance, altitude and lit fraction from the site, from
// the ephemeris's Moon and Sun at the observer's instant.
Moon_at
moon_from(const Ephemeris &ephemeris, const Geodetic &site, Utc_time utc,
    const Leap_table &leap_seconds)
{
    const Earth_orientation none;
    const Precise_observer here =
        precise_observer(ephemeris, utc, &site, leap_seconds, none);
    const Vec3 moon = ephemeris.moon(here.t).position;
    const Vec3 sun = ephemeris.sun(here.t).position;
    const Vec3 to_moon = {moon[0] - here.barycentric_au[0],
        moon[1] - here.barycentric_au[1], moon[2] - here.barycentric_au[2]};
    Moon_at out;
    out.distance_au = std::sqrt(dot(to_moon, to_moon));
    const Vec3 toward = unit(to_moon);
    out.dec_deg = std::asin(toward[2]) / k_deg;
    out.ra_deg = std::atan2(toward[1], toward[0]) / k_deg;
    if (out.ra_deg < 0.0) {
        out.ra_deg += 360.0;
    }
    out.altitude_deg =
        altitude_of(zenith_of(site, utc, leap_seconds), toward);
    // The angle at the Moon between the Sun and the observer.
    const Vec3 moon_to_sun = unit({sun[0] - moon[0], sun[1] - moon[1],
        sun[2] - moon[2]});
    const Vec3 moon_to_here = {-toward[0], -toward[1], -toward[2]};
    out.lit = 0.5 * (1.0 + dot(moon_to_sun, moon_to_here));
    return out;
}

// Seconds: 60 * widths * seeing / rate, infinite for a rate of 0. Throws
// std::invalid_argument unless the seeing and the widths are above 0 and the
// rate is not negative.
double
exposure_for_trail(double rate_arcsec_per_min, double seeing_arcsec,
    double widths)
{
    if (!(seeing_arcsec > 0.0) || !(widths > 0.0) ||
        !(rate_arcsec_per_min >= 0.0)) {
        throw std::invalid_argument("exposure_for_trail: the seeing and "
            "the widths must be above 0 and the rate not negative");
    }
    if (rate_arcsec_per_min == 0.0) {
        return std::numeric_limits<double>::infinity();
    }
    return 60.0 * widths * seeing_arcsec / rate_arcsec_per_min;
}

// 12:00 UTC of the date, moved 240 s earlier for each degree of east
// longitude. Throws std::invalid_argument when the date cannot be parsed.
Utc_time
local_noon(const Geodetic &site, int year, int month, int day)
{
    char text[40];
    std::snprintf(text, sizeof text, "%04d-%02d-%02dT12:00:00", year, month,
        day);
    const auto noon = parse_utc(text);
    if (!noon) {
        throw std::invalid_argument("local_noon: not a date");
    }
    // East of Greenwich, noon comes earlier in UTC.
    double east_deg = std::fmod(site.east_longitude / k_deg, 360.0);
    if (east_deg > 180.0) {
        east_deg -= 360.0;
    } else if (east_deg < -180.0) {
        east_deg += 360.0;
    }
    return add_seconds(*noon, -east_deg * 240.0);
}

// Looks for the first stretch with the Sun below the limit in 5-minute steps
// over the 24 hours from `noon`, then finds each end to within half a minute
// by halving. `any` stays false when there is none.
Dark_hours
dark_hours(const Geodetic &site, Utc_time noon, double sun_limit_deg,
    const Leap_table &leap_seconds)
{
    Dark_hours out;
    const auto below = [&](double minutes) {
        return sun_altitude_deg(site, add_seconds(noon, 60.0 * minutes),
            leap_seconds) < sun_limit_deg;
    };
    // The first stretch below the limit, by 5-minute steps, then each end
    // to the minute by halving.
    const double step = 5.0;
    double first = -1.0;
    double last = -1.0;
    for (double m = 0.0; m <= 1440.0; m += step) {
        if (below(m)) {
            if (first < 0.0) {
                first = m;
            }
            last = m;
        } else if (first >= 0.0) {
            break;
        }
    }
    if (first < 0.0) {
        return out;
    }
    const auto refine = [&](double outside, double inside) {
        while (std::fabs(inside - outside) > 0.5) {
            const double mid = 0.5 * (inside + outside);
            (below(mid) ? inside : outside) = mid;
        }
        return inside;
    };
    const double start = first > 0.0 ? refine(first - step, first) : 0.0;
    const double end = last < 1440.0 ? refine(last + step, last) : 1440.0;
    out.any = true;
    out.start = add_seconds(noon, 60.0 * start);
    out.end = add_seconds(noon, 60.0 * end);
    out.hours = (end - start) / 60.0;
    return out;
}

// Predicts every record that passes the options' filters at each step of the
// dark stretch, in parallel, and returns those within the limits of altitude,
// hours and brightness, sorted by best time and then by index. Empty when
// there is no dark stretch or the step is not above 0.
std::vector<Target>
plan_targets(const Orbit_catalog &catalog, const Geodetic &site,
    const Dark_hours &dark, const Plan_options &options,
    const Leap_table &leap_seconds)
{
    std::vector<Target> out;
    if (!dark.any || !(options.step_minutes > 0.0)) {
        return out;
    }
    // The observer and the zenith at each step of the dark stretch, and
    // 10 minutes after each, for the motion.
    struct Step {
        Utc_time when;
        Observer observer;
        Observer later;
        Vec3 zenith{};
    };
    std::vector<Step> steps;
    const double span_minutes = dark.hours * 60.0;
    const long count =
        std::max(2L, std::lround(span_minutes / options.step_minutes) + 1);
    const double step_minutes = span_minutes / static_cast<double>(count - 1);
    for (long k = 0; k < count; ++k) {
        Step s;
        s.when = add_seconds(dark.start, 60.0 * step_minutes * k);
        s.observer = approximate_observer(s.when, &site, leap_seconds);
        s.later = approximate_observer(add_seconds(s.when, 600.0), &site,
            leap_seconds);
        s.zenith = zenith_of(site, s.when, leap_seconds);
        steps.push_back(s);
    }
    const Step &middle = steps[steps.size() / 2];
    std::mutex gather;
    parallel_ranges(static_cast<long>(catalog.records.size()),
        options.threads, [&](long begin, long end) {
        std::vector<Target> mine;
        for (long i = begin; i < end; ++i) {
            const Orbit_record &record =
                catalog.records[static_cast<std::size_t>(i)];
            if (!options.only.empty() && std::find(options.only.begin(),
                options.only.end(), std::string(record.packed)) ==
                options.only.end()) {
                continue;
            }
            if ((options.near_earth_only && !record.is_near_earth()) ||
                (options.numbered_only && !record.is_numbered()) ||
                !std::isfinite(record.h) || !(record.eccentricity < 1.0)) {
                continue;
            }
            const Elements elements = elements_of(record);
            const double g = std::isfinite(record.g) ? record.g :
                k_default_slope;
            // A first look at the middle of the night: an object far
            // fainter than wanted then is not within reach at its best.
            const Sky_prediction first =
                predict_two_body(elements, record.h, g, middle.observer);
            if (!(first.v_mag < options.faintest_v + 1.5)) {
                continue;
            }
            Target target;
            target.index = i;
            target.altitude_deg = -90.0;
            long up = 0;
            std::size_t best = 0;
            for (std::size_t k = 0; k < steps.size(); ++k) {
                const Sky_prediction at = predict_two_body(elements,
                    record.h, g, steps[k].observer);
                const double altitude = altitude_of(steps[k].zenith,
                    direction(at.ra_deg, at.dec_deg));
                if (altitude >= options.least_altitude_deg) {
                    ++up;
                }
                if (altitude > target.altitude_deg) {
                    target.altitude_deg = altitude;
                    target.at = at;
                    best = k;
                }
            }
            target.hours = static_cast<double>(up) * step_minutes / 60.0;
            if (target.altitude_deg < options.least_altitude_deg ||
                target.hours < options.least_hours ||
                !(target.at.v_mag > options.brightest_v) ||
                !(target.at.v_mag <= options.faintest_v)) {
                continue;
            }
            target.best = steps[best].when;
            const Sky_prediction next = predict_two_body(elements, record.h,
                g, steps[best].later);
            sky_motion(target.at, next, 10.0, target.rate_arcsec_per_min,
                target.pa_deg);
            mine.push_back(target);
        }
        const std::lock_guard<std::mutex> lock(gather);
        out.insert(out.end(), mine.begin(), mine.end());
    });
    std::sort(out.begin(), out.end(), [](const Target &a, const Target &b) {
        if (a.best.ns != b.best.ns) {
            return a.best.ns < b.best.ns;
        }
        return a.index < b.index;
    });
    return out;
}

}  // namespace objectica
