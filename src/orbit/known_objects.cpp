// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          known_objects.cpp
// Purpose:       Known objects in solved frames: predictions per frame,
//                matching to sources, residuals along and across the
//                motion, the track test and the summaries. The interface,
//                units and conventions are in known_objects.hpp.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "known_objects.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace objectica {

namespace {

constexpr double k_deg = 3.14159265358979323846 / 180.0;
const double k_nan = std::numeric_limits<double>::quiet_NaN();

// The median of the values, the mean of the middle 2 when their count is even;
// not-a-number when there are none.
double
median_of(std::vector<double> v)
{
    if (v.empty()) {
        return k_nan;
    }
    std::sort(v.begin(), v.end());
    const std::size_t n = v.size();
    return n % 2 == 1 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

// 1.4826 times the median distance from the median: the standard
// deviation of a normal sample, unmoved by a minority of outliers.
double
robust_scatter(const std::vector<double> &v, double middle)
{
    std::vector<double> away;
    away.reserve(v.size());
    for (const double x : v) {
        away.push_back(std::fabs(x - middle));
    }
    return 1.4826 * median_of(std::move(away));
}

// x times x.
double
square(double x)
{
    return x * x;
}

}  // namespace

// The object's place and motion at each frame, each integration started where
// the last successful one arrived. Throws std::invalid_argument when the 2
// lists of observers differ in length or `minutes` is not above 0.
std::vector<Known_prediction>
predict_for_frames(const Ephemeris &ephemeris, const Elements &elements,
    double h, double g, const std::vector<Precise_observer> &now,
    const std::vector<Precise_observer> &later, double minutes)
{
    if (now.size() != later.size()) {
        throw std::invalid_argument("predict_for_frames: an observer "
            "'later' is needed for every frame");
    }
    if (!(minutes > 0.0)) {
        throw std::invalid_argument("predict_for_frames: the span for the "
            "motion must be above 0");
    }
    std::vector<Known_prediction> out(now.size());
    // The epoch may be months from the night, so the orbit is carried
    // there once and then stepped from frame to frame.
    Orbit_start from = orbit_start(ephemeris, elements);
    for (std::size_t i = 0; i < now.size(); ++i) {
        try {
            Orbit_start arrived;
            out[i].at = predict_precise(ephemeris, from, now[i], h, g,
                &arrived);
            const Sky_prediction next = predict_precise(ephemeris, arrived,
                later[i], h, g);
            sky_motion(out[i].at, next, minutes, out[i].rate_arcsec_per_min,
                out[i].pa_deg);
            out[i].done = true;
            from = arrived;
        } catch (const std::exception &) {
            out[i].done = false;
        }
    }
    return out;
}

// The source's place less the predicted one in arcseconds, in right ascension
// and declination and along and across the motion at pa_deg.
Residual
residual_of(double predicted_ra_deg, double predicted_dec_deg, double pa_deg,
    const Known_source &source)
{
    Residual r;
    double d_ra = source.ra_deg - predicted_ra_deg;
    d_ra -= 360.0 * std::round(d_ra / 360.0);
    r.ra_arcsec = 3600.0 * d_ra * std::cos(predicted_dec_deg * k_deg);
    r.dec_arcsec = 3600.0 * (source.dec_deg - predicted_dec_deg);
    r.sigma_ra_arcsec = source.sigma_ra_arcsec;
    r.sigma_dec_arcsec = source.sigma_dec_arcsec;
    // The motion's direction is (sin pa, cos pa) in (east, north), and
    // "across" is the direction 90 degrees further round.
    const double s = std::sin(pa_deg * k_deg);
    const double c = std::cos(pa_deg * k_deg);
    r.along_arcsec = r.ra_arcsec * s + r.dec_arcsec * c;
    r.across_arcsec = r.ra_arcsec * c - r.dec_arcsec * s;
    r.sigma_along_arcsec = std::sqrt(square(r.sigma_ra_arcsec * s) +
        square(r.sigma_dec_arcsec * c));
    r.sigma_across_arcsec = std::sqrt(square(r.sigma_ra_arcsec * c) +
        square(r.sigma_dec_arcsec * s));
    return r;
}

// Counts the sources within the matching radius of the predicted place, takes
// the nearest, and sets the status from the count and that source's flags.
Known_match
match_known(double predicted_ra_deg, double predicted_dec_deg, double pa_deg,
    const std::vector<Known_source> &sources, const Match_options &options)
{
    if (!std::isfinite(predicted_ra_deg) ||
        !std::isfinite(predicted_dec_deg) ||
        std::fabs(predicted_dec_deg) > 90.0 - 1.0 / 60.0) {
        throw std::domain_error("match_known: the predicted place is not "
            "finite or is within 1 arcminute of a pole");
    }
    if (!(options.least_radius_arcsec > 0.0) || !(options.sigmas > 0.0) ||
        !(options.prediction_sigma_arcsec >= 0.0) ||
        !(options.largest_radius_arcsec >= options.least_radius_arcsec)) {
        throw std::domain_error("match_known: the radius and the number "
            "of sigmas must be above 0");
    }
    Known_match match;
    const double cos_dec = std::cos(predicted_dec_deg * k_deg);
    double nearest = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const Known_source &s = sources[i];
        if (!std::isfinite(s.ra_deg) || !std::isfinite(s.dec_deg)) {
            continue;       // not measured
        }
        const double d_dec = 3600.0 * (s.dec_deg - predicted_dec_deg);
        if (std::fabs(d_dec) > 3600.0) {
            continue;
        }
        double d_ra = s.ra_deg - predicted_ra_deg;
        d_ra -= 360.0 * std::round(d_ra / 360.0);
        const double separation = std::hypot(3600.0 * d_ra * cos_dec, d_dec);
        // The source's own uncertainty: the larger coordinate's, so the
        // circle is not too small in either direction.
        double own = std::max(s.sigma_ra_arcsec, s.sigma_dec_arcsec);
        if (!std::isfinite(own)) {
            own = 0.0;
        }
        const double radius = std::min(options.largest_radius_arcsec,
            std::max(options.least_radius_arcsec, options.sigmas *
            std::hypot(own, options.prediction_sigma_arcsec)));
        if (separation > radius) {
            continue;
        }
        ++match.inside;
        if (separation < nearest) {
            nearest = separation;
            match.row = static_cast<long>(i);
        }
    }
    if (match.inside == 0) {
        return match;
    }
    const Known_source &chosen = sources[static_cast<std::size_t>(match.row)];
    match.separation_arcsec = nearest;
    match.residual = residual_of(predicted_ra_deg, predicted_dec_deg, pa_deg,
        chosen);
    if (match.inside > 1) {
        match.status = Match_status::Crowded;
    } else if (chosen.on_star) {
        match.status = Match_status::OnStar;
    } else if (chosen.spoiled) {
        match.status = Match_status::Spoiled;
    } else {
        match.status = Match_status::Found;
    }
    return match;
}

// count * pi * radius^2 over the frame's area in square arcseconds. Throws
// std::domain_error for a negative count or radius or a frame of no area.
double
chance_sources(long count, long width, long height, double arcsec_per_pixel,
    double radius_arcsec)
{
    if (count < 0 || width <= 0 || height <= 0 ||
        !(arcsec_per_pixel > 0.0) || !(radius_arcsec >= 0.0)) {
        throw std::domain_error("chance_sources: the frame has no area or "
            "the radius is under 0");
    }
    const double area = arcsec_per_pixel * arcsec_per_pixel *
        static_cast<double>(width) * static_cast<double>(height);
    return static_cast<double>(count) * 3.14159265358979323846 *
        radius_arcsec * radius_arcsec / area;
}

// Drops each kept measurement whose residual in either coordinate lies too far
// from the kept ones' median, and returns how many. Returns -1 and drops
// nothing when fewer than options.least are kept.
int
judge_track(std::vector<Known_measurement> &track,
    const Track_options &options)
{
    std::vector<double> ra;
    std::vector<double> dec;
    for (const Known_measurement &m : track) {
        if (m.kept) {
            ra.push_back(m.residual.ra_arcsec);
            dec.push_back(m.residual.dec_arcsec);
        }
    }
    if (static_cast<int>(ra.size()) < options.least) {
        return -1;
    }
    const double mid_ra = median_of(ra);
    const double mid_dec = median_of(dec);
    const double wide_ra = robust_scatter(ra, mid_ra);
    const double wide_dec = robust_scatter(dec, mid_dec);
    int dropped = 0;
    for (Known_measurement &m : track) {
        if (!m.kept) {
            continue;
        }
        const double limit_ra = std::max(options.floor_arcsec,
            options.sigmas * std::hypot(m.residual.sigma_ra_arcsec, wide_ra));
        const double limit_dec = std::max(options.floor_arcsec,
            options.sigmas *
            std::hypot(m.residual.sigma_dec_arcsec, wide_dec));
        if (std::fabs(m.residual.ra_arcsec - mid_ra) > limit_ra ||
            std::fabs(m.residual.dec_arcsec - mid_dec) > limit_dec) {
            m.kept = false;
            ++dropped;
        }
    }
    return dropped;
}

namespace {

// A weight from a claimed uncertainty; one that is not above 0 is given
// the weight of 1 milliarcsecond so it cannot divide by 0.
double
weight_of(double sigma)
{
    const double s = std::isfinite(sigma) && sigma > 1e-3 ? sigma : 1e-3;
    return 1.0 / (s * s);
}

}  // namespace

// Weighted means, scatter, chi2 and the implied clock offset of the track's
// kept measurements. With none kept the count is 0 and the rest keep their
// defaults.
Object_summary
summarize_object(const std::vector<Known_measurement> &track,
    double prediction_sigma_arcsec)
{
    Object_summary out;
    double w_ra = 0.0;
    double w_dec = 0.0;
    double w_along = 0.0;
    double w_across = 0.0;
    double s_ra = 0.0;
    double s_dec = 0.0;
    double s_along = 0.0;
    double s_across = 0.0;
    double s_rate = 0.0;
    for (const Known_measurement &m : track) {
        if (!m.kept) {
            continue;
        }
        const Residual &r = m.residual;
        ++out.count;
        s_ra += weight_of(r.sigma_ra_arcsec) * r.ra_arcsec;
        w_ra += weight_of(r.sigma_ra_arcsec);
        s_dec += weight_of(r.sigma_dec_arcsec) * r.dec_arcsec;
        w_dec += weight_of(r.sigma_dec_arcsec);
        s_along += weight_of(r.sigma_along_arcsec) * r.along_arcsec;
        w_along += weight_of(r.sigma_along_arcsec);
        s_across += weight_of(r.sigma_across_arcsec) * r.across_arcsec;
        w_across += weight_of(r.sigma_across_arcsec);
        s_rate += m.rate_arcsec_per_min;
    }
    if (out.count == 0) {
        return out;
    }
    out.mean_ra_arcsec = s_ra / w_ra;
    out.mean_dec_arcsec = s_dec / w_dec;
    out.mean_along_arcsec = s_along / w_along;
    out.mean_across_arcsec = s_across / w_across;
    out.sigma_mean_along_arcsec = 1.0 / std::sqrt(w_along);
    out.mean_rate_arcsec_per_min = s_rate / out.count;
    if (out.count >= 2) {
        double q_ra = 0.0;
        double q_dec = 0.0;
        for (const Known_measurement &m : track) {
            if (!m.kept) {
                continue;
            }
            const Residual &r = m.residual;
            const double d_ra = r.ra_arcsec - out.mean_ra_arcsec;
            const double d_dec = r.dec_arcsec - out.mean_dec_arcsec;
            q_ra += d_ra * d_ra;
            q_dec += d_dec * d_dec;
            out.chi2 += d_ra * d_ra * weight_of(r.sigma_ra_arcsec) +
                d_dec * d_dec * weight_of(r.sigma_dec_arcsec);
        }
        out.scatter_ra_arcsec = std::sqrt(q_ra / (out.count - 1));
        out.scatter_dec_arcsec = std::sqrt(q_dec / (out.count - 1));
        out.freedom = 2 * (out.count - 1);
    }
    const double per_second = out.mean_rate_arcsec_per_min / 60.0;
    if (per_second > 0.0) {
        out.clock_s = out.mean_along_arcsec / per_second;
        out.sigma_clock_s = std::hypot(out.sigma_mean_along_arcsec,
            prediction_sigma_arcsec) / per_second;
    }
    return out;
}

// The night's summary from each object's: weighted means, scatter between
// objects, 1 clock offset, the ratio of scatter to claimed uncertainty, and
// the floor that would bring that ratio to 1.
Night_summary
summarize_night(const std::vector<std::vector<Known_measurement>> &tracks,
    double prediction_sigma_arcsec)
{
    Night_summary out;
    std::vector<Object_summary> objects;
    for (const std::vector<Known_measurement> &track : tracks) {
        const Object_summary one =
            summarize_object(track, prediction_sigma_arcsec);
        if (one.count > 0) {
            objects.push_back(one);
        }
    }
    out.objects = static_cast<int>(objects.size());
    if (objects.empty()) {
        return out;
    }
    double chi2 = 0.0;
    double w_sum = 0.0;
    double s_ra = 0.0;
    double s_dec = 0.0;
    double clock_top = 0.0;
    double clock_under = 0.0;
    for (const Object_summary &o : objects) {
        out.measurements += o.count;
        chi2 += o.chi2;
        out.freedom += o.freedom;
        // An object's mean is as uncertain as its measurements make it,
        // with the orbit's own error added; the latter does not average
        // down over a night.
        const double w = 1.0 / (square(o.sigma_mean_along_arcsec) +
            square(prediction_sigma_arcsec));
        w_sum += w;
        s_ra += w * o.mean_ra_arcsec;
        s_dec += w * o.mean_dec_arcsec;
        const double per_second = o.mean_rate_arcsec_per_min / 60.0;
        if (per_second > 0.0) {
            // Least squares for 1 offset t in: along = t * rate.
            clock_top += w * o.mean_along_arcsec * per_second;
            clock_under += w * per_second * per_second;
        }
    }
    out.mean_ra_arcsec = s_ra / w_sum;
    out.mean_dec_arcsec = s_dec / w_sum;
    if (objects.size() >= 2) {
        double q_ra = 0.0;
        double q_dec = 0.0;
        for (const Object_summary &o : objects) {
            q_ra += square(o.mean_ra_arcsec - out.mean_ra_arcsec);
            q_dec += square(o.mean_dec_arcsec - out.mean_dec_arcsec);
        }
        out.between_ra_arcsec = std::sqrt(q_ra / (objects.size() - 1.0));
        out.between_dec_arcsec = std::sqrt(q_dec / (objects.size() - 1.0));
    }
    if (clock_under > 0.0) {
        out.clock_s = clock_top / clock_under;
        out.sigma_clock_s = 1.0 / std::sqrt(clock_under);
        double chi2_clock = 0.0;
        int moving = 0;
        for (const Object_summary &o : objects) {
            const double per_second = o.mean_rate_arcsec_per_min / 60.0;
            if (per_second > 0.0) {
                const double w = 1.0 / (square(o.sigma_mean_along_arcsec) +
                    square(prediction_sigma_arcsec));
                chi2_clock += w * square(o.mean_along_arcsec -
                    out.clock_s * per_second);
                ++moving;
            }
        }
        if (moving >= 2) {
            out.clock_disagreement = std::sqrt(chi2_clock / (moving - 1));
            if (out.clock_disagreement > 1.0) {
                out.sigma_clock_s *= out.clock_disagreement;
            }
        }
    }
    if (out.freedom > 0) {
        out.ratio = std::sqrt(chi2 / out.freedom);
    }
    if (out.freedom > 0 && out.ratio > 1.0) {
        // The floor f with: sum of (residual - mean)^2 / (sigma^2 + f^2)
        // equal to the degrees of freedom. The sum falls as f grows, so
        // bisection finds it. The means are those already found, not
        // refitted with the new weights.
        std::vector<double> squares;
        std::vector<double> variances;
        for (const std::vector<Known_measurement> &track : tracks) {
            const Object_summary o =
                summarize_object(track, prediction_sigma_arcsec);
            if (o.count < 2) {
                continue;
            }
            for (const Known_measurement &m : track) {
                if (!m.kept) {
                    continue;
                }
                squares.push_back(
                    square(m.residual.ra_arcsec - o.mean_ra_arcsec));
                variances.push_back(1.0 / weight_of(
                    m.residual.sigma_ra_arcsec));
                squares.push_back(
                    square(m.residual.dec_arcsec - o.mean_dec_arcsec));
                variances.push_back(1.0 / weight_of(
                    m.residual.sigma_dec_arcsec));
            }
        }
        double low = 0.0;
        double high = 1.0;
        const auto excess = [&](double f) {
            double sum = 0.0;
            for (std::size_t i = 0; i < squares.size(); ++i) {
                sum += squares[i] / (variances[i] + f * f);
            }
            return sum - out.freedom;
        };
        while (excess(high) > 0.0 && high < 1e4) {
            high *= 2.0;
        }
        for (int pass = 0; pass < 60; ++pass) {
            const double mid = 0.5 * (low + high);
            if (excess(mid) > 0.0) {
                low = mid;
            } else {
                high = mid;
            }
        }
        out.implied_floor_arcsec = 0.5 * (low + high);
    }
    return out;
}

}  // namespace objectica
