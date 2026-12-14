// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          screening.cpp
// Purpose:       The observer from the approximate Earth, the astrometric place
//                of a body on a fixed ellipse, the H, G magnitude, the drift
//                model and the screening of a whole orbit file on all cores. See
//                screening.hpp.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "screening.hpp"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <stdexcept>

#include "earth_approx.hpp"
#include "parallel.hpp"

namespace objectica {

namespace {

constexpr double k_pi = 3.14159265358979323846;
constexpr double k_degree = k_pi / 180.0;
constexpr double k_rad_to_arcsec = 180.0 * 3600.0 / k_pi;
// The WGS 84 equatorial radius, meters, as in site_position.cpp.
constexpr double k_earth_radius_m = 6378137.0;

// a less b, component by component.
Vec3
minus(const Vec3 &a, const Vec3 &b)
{
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

// The scalar product of a and b.
double
dot(const Vec3 &a, const Vec3 &b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// The drift model's 3 rows: span in days, largest drift in arcseconds
// (ephemeris research report, section 9, columns "Span" and "Maximum").
struct Drift_row {
    double days;
    double main_belt;
    double near_earth;
};

constexpr Drift_row k_drift[] = {
    {30.0, 1.3, 130.0},
    {100.0, 12.8, 157.0},
    {500.0, 663.0, 1430.0},
};

}  // namespace

// The approximate Earth at the instant in TT, plus the site's vector when one
// is given, with UT1 - UTC and the pole taken as 0. Without a site the Earth's
// radius is added to the stated error.
Observer
approximate_observer(Utc_time utc, const Geodetic *site,
    const Leap_table &leap_seconds)
{
    const auto leap = leap_seconds.lookup(utc);
    if (!leap) {
        throw std::domain_error("approximate_observer: UTC before 1972 is "
            "not handled");
    }
    const Julian_date tt = tt_from_utc(utc, leap->seconds);
    Observer out;
    out.jd_tt = tt.day + tt.fraction;
    out.heliocentric_au = approximate_earth(out.jd_tt);
    out.position_error_au = k_approx_earth_error_au;
    if (site != nullptr) {
        const Site_position place =
            site_in_gcrs(*site, utc, leap_seconds, Earth_orientation());
        for (int k = 0; k < 3; ++k) {
            out.heliocentric_au[k] += place.gcrs_m[k] / k_au_m;
        }
    } else {
        out.position_error_au += k_earth_radius_m / k_au_m;
    }
    return out;
}

// The H, G magnitude from the 2 phase functions; distances in au, phase in
// radians.
double
hg_magnitude(double h, double g, double r_au, double delta_au,
    double phase_rad)
{
    const double half = std::tan(0.5 * phase_rad);
    const double phi1 = std::exp(-3.33 * std::pow(half, 0.63));
    const double phi2 = std::exp(-1.87 * std::pow(half, 1.22));
    return h + 5.0 * std::log10(r_au * delta_au) -
        2.5 * std::log10((1.0 - g) * phi1 + g * phi2);
}

// The place on the ellipse as the observer sees it after 4 passes of
// light-time, the first with none: right ascension, declination, distances,
// phase and magnitude.
Sky_prediction
predict_two_body(const Elements &elements, double h, double g,
    const Observer &observer)
{
    // The light seen at the observer's time left the object earlier, by
    // the distance over the speed of light. Each pass uses the distance of
    // the one before; the third changes the place by under 1e-9 arcsecond.
    double light_time = 0.0;
    Vec3 sun_to_object{};
    Vec3 line{};
    double delta = 0.0;
    for (int pass = 0; pass < 4; ++pass) {
        sun_to_object =
            heliocentric_position(elements, observer.jd_tt - light_time);
        line = minus(sun_to_object, observer.heliocentric_au);
        delta = norm(line);
        light_time = delta / k_light_au_per_day;
    }
    Sky_prediction out;
    out.delta_au = delta;
    out.r_au = norm(sun_to_object);
    out.light_time_days = light_time;
    double ra = std::atan2(line[1], line[0]) / k_degree;
    if (ra < 0.0) {
        ra += 360.0;
    }
    out.ra_deg = ra;
    out.dec_deg = std::asin(std::clamp(line[2] / delta, -1.0, 1.0)) / k_degree;
    // The angle at the object between the Sun and the observer.
    const double cos_phase =
        dot(sun_to_object, line) / (out.r_au * delta);
    const double phase = std::acos(std::clamp(cos_phase, -1.0, 1.0));
    out.phase_deg = phase / k_degree;
    if (std::isfinite(h)) {
        out.v_mag = hg_magnitude(h, std::isfinite(g) ? g : k_default_slope,
            out.r_au, delta, phase);
    }
    return out;
}

// The angle in degrees between 2 places given in degrees, by the haversine
// formula.
double
sky_separation_deg(double ra1_deg, double dec1_deg, double ra2_deg,
    double dec2_deg)
{
    const double d1 = dec1_deg * k_degree;
    const double d2 = dec2_deg * k_degree;
    const double s_dec = std::sin(0.5 * (d2 - d1));
    const double s_ra = std::sin(0.5 * (ra2_deg - ra1_deg) * k_degree);
    const double h = s_dec * s_dec + std::cos(d1) * std::cos(d2) * s_ra * s_ra;
    return 2.0 * std::asin(std::sqrt(std::min(1.0, h))) / k_degree;
}

// The drift for the size of the span, from the rows above: growing as the
// square of the span under the first row, and by a power law between rows and
// beyond the last.
double
two_body_drift_arcsec(double span_days, bool near_earth)
{
    const double span = std::fabs(span_days);
    const auto value = [near_earth](const Drift_row &row) {
        return near_earth ? row.near_earth : row.main_belt;
    };
    if (span <= k_drift[0].days) {
        // Under the first span the model's own growth is about quadratic.
        const double ratio = span / k_drift[0].days;
        return value(k_drift[0]) * ratio * ratio;
    }
    // A straight line between rows in the logarithms of both, and the last
    // pair's line beyond the last row.
    const int upper = span <= k_drift[1].days ? 1 : 2;
    const Drift_row &a = k_drift[upper - 1];
    const Drift_row &b = k_drift[upper];
    const double slope = std::log(value(b) / value(a)) /
        std::log(b.days / a.days);
    return value(a) * std::pow(span / a.days, slope);
}

// The rate from the separation of the 2 places over the size of `minutes`, and
// the position angle from the differences east and north, reversed when
// `minutes` is negative.
void
sky_motion(const Sky_prediction &first, const Sky_prediction &second,
    double minutes, double &rate_arcsec_per_min, double &pa_deg)
{
    const double moved = sky_separation_deg(first.ra_deg, first.dec_deg,
        second.ra_deg, second.dec_deg);
    rate_arcsec_per_min = moved * 3600.0 / std::fabs(minutes);
    double d_ra = second.ra_deg - first.ra_deg;
    if (d_ra > 180.0) {
        d_ra -= 360.0;
    } else if (d_ra < -180.0) {
        d_ra += 360.0;
    }
    const double east = d_ra * std::cos(first.dec_deg * k_degree);
    const double north = second.dec_deg - first.dec_deg;
    const double sign = minutes > 0.0 ? 1.0 : -1.0;
    double pa = std::atan2(sign * east, sign * north) / k_degree;
    if (pa < 0.0) {
        pa += 360.0;
    }
    pa_deg = pa;
}

// Predicts every closed orbit of the catalog in parallel, keeps those inside
// the field, its margin or the near-Earth reach, and sorts them brightest
// first, those of unknown brightness last, then by index.
std::vector<Screen_candidate>
screen_two_body(const Orbit_catalog &catalog, const Observer &observer,
    const Observer *later, const Screen_field &field,
    const Screen_options &options)
{
    std::vector<Screen_candidate> found;
    std::mutex guard;
    const long count = static_cast<long>(catalog.records.size());
    const double minutes = later != nullptr ?
        (later->jd_tt - observer.jd_tt) * 1440.0 : 0.0;
    parallel_ranges(count, options.threads,
        [&](long first, long last) {
            std::vector<Screen_candidate> mine;
            for (long i = first; i < last; ++i) {
                const Orbit_record &record = catalog.records[i];
                if (!(record.semimajor_axis_au > 0.0) ||
                    !(record.eccentricity >= 0.0) ||
                    !(record.eccentricity < 1.0)) {
                    continue;
                }
                const Elements el = elements_of(record);
                const Sky_prediction at =
                    predict_two_body(el, record.h, record.g, observer);
                if (std::isfinite(options.faintest_v) &&
                    std::isfinite(at.v_mag) &&
                    at.v_mag > options.faintest_v) {
                    continue;
                }
                const bool near_earth = record.is_near_earth();
                const double span = observer.jd_tt - record.epoch_jd_tt;
                const double asked = options.drift_factor *
                    two_body_drift_arcsec(span, near_earth) +
                    observer.position_error_au / at.delta_au *
                    k_rad_to_arcsec;
                const double margin =
                    std::min(asked, options.largest_margin_deg * 3600.0);
                const double from_center = sky_separation_deg(field.ra_deg,
                    field.dec_deg, at.ra_deg, at.dec_deg);
                Screen_candidate c;
                if (from_center <= field.radius_deg) {
                    c.status = Screen_status::InField;
                } else if (from_center <=
                    field.radius_deg + margin / 3600.0) {
                    c.status = Screen_status::InMargin;
                } else if (near_earth && from_center <=
                    field.radius_deg + options.near_earth_reach_deg) {
                    c.status = Screen_status::NearEarthReach;
                } else {
                    continue;
                }
                c.index = i;
                c.at = at;
                c.from_center_deg = from_center;
                c.margin_arcsec = margin;
                c.margin_capped = asked > margin;
                c.span_days = span;
                if (later != nullptr && minutes != 0.0) {
                    const Sky_prediction then =
                        predict_two_body(el, record.h, record.g, *later);
                    sky_motion(at, then, minutes, c.rate_arcsec_per_min,
                        c.motion_pa_deg);
                }
                mine.push_back(c);
            }
            const std::lock_guard<std::mutex> lock(guard);
            found.insert(found.end(), mine.begin(), mine.end());
        });
    std::sort(found.begin(), found.end(),
        [](const Screen_candidate &a, const Screen_candidate &b) {
            const bool a_known = std::isfinite(a.at.v_mag);
            const bool b_known = std::isfinite(b.at.v_mag);
            if (a_known != b_known) {
                return a_known;
            }
            if (a_known && a.at.v_mag != b.at.v_mag) {
                return a.at.v_mag < b.at.v_mag;
            }
            return a.index < b.index;
        });
    return found;
}

}  // namespace objectica
