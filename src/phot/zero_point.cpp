// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          zero_point.cpp
// Purpose:       The brightness scale of a frame: the zero point and color
//                term that turn a measured flux into a catalog magnitude,
//                fitted from the reference stars the plate solution
//                matched, and the frame's limiting magnitude.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "zero_point.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace objectica {

namespace {

// 2.5 / ln(10): a small relative error in flux as magnitudes.
constexpr double k_mag_per_relative = 1.0857362047581294;
// The median absolute value of a normal error, in standard deviations.
constexpr double k_median_abs = 0.6744897501960817;

// Sources whose flux is not a clean measurement of 1 star, and stars
// whose catalog magnitude is not that of 1 steady star with colors.
constexpr std::uint16_t k_unfit_source = k_src_edge | k_src_saturated |
    k_src_bad | k_src_blended | k_src_not_measured | k_src_trailed |
    k_src_shape_differs;
constexpr std::uint16_t k_unfit_star = k_ref_no_color | k_ref_duplicated |
    k_ref_poor_fit | k_ref_no_magnitude;

struct Scale_star {
    std::size_t at = 0;         // place in the output list
    double y = 0.0;             // catalog magnitude + 2.5 log10(flux)
    double color = 0.0;         // less the pivot
    double sigma = 0.0;
    double g = 0.0;
};

// A printf format filled with up to 3 numbers, as a string.
std::string
text(const char *format, double a, double b = 0.0, double c = 0.0)
{
    char buffer[300];
    std::snprintf(buffer, sizeof buffer, format, a, b, c);
    return buffer;
}

// The value a fraction `share` of the way through the sorted list.
double
percentile(std::vector<double> values, double share)
{
    if (values.empty()) {
        return std::nan("");
    }
    std::sort(values.begin(), values.end());
    const std::size_t at = static_cast<std::size_t>(
        share * static_cast<double>(values.size() - 1) + 0.5);
    return values[std::min(at, values.size() - 1)];
}

// The scatter that, added in quadrature to each star's own error, makes
// the residuals as large as they are at their median. 0 when the stars'
// own errors already account for them.
double
unexplained_scatter(const std::vector<double> &residual,
    const std::vector<double> &sigma)
{
    const auto median_ratio = [&](double extra) {
        std::vector<double> ratio(residual.size());
        for (std::size_t i = 0; i < residual.size(); ++i) {
            ratio[i] = std::fabs(residual[i]) / std::hypot(sigma[i], extra);
        }
        std::nth_element(ratio.begin(), ratio.begin() + ratio.size() / 2,
            ratio.end());
        return ratio[ratio.size() / 2];
    };
    double high = 0.0;
    for (double r : residual) {
        high = std::max(high, std::fabs(r));
    }
    if (residual.empty() || !(high > 0.0) ||
        median_ratio(1.0e-9) <= k_median_abs) {
        return 0.0;
    }
    high /= k_median_abs;
    double low = 0.0;
    for (int i = 0; i < 60; ++i) {
        const double middle = 0.5 * (low + high);
        if (median_ratio(middle) > k_median_abs) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return 0.5 * (low + high);
}

// A card holding a number, written with 6 decimals.
Card
number_card(const std::string &key, double value, const std::string &comment)
{
    char buffer[40];
    std::snprintf(buffer, sizeof buffer, "%.6f", value);
    Card card;
    card.key = key;
    card.value = buffer;
    card.comment = comment;
    return card;
}

}  // namespace

// Keeps the clean, bright matched stars with colors, fits the zero point
// (and the color term when the stars span enough color) by weighted least
// squares with outlying stars set aside, and finds the limiting magnitude
// from the frame's faint sources.
Zero_point
fit_zero_point(const std::vector<Source> &sources,
    const std::vector<Reference_star> &stars,
    const std::vector<Star_residual> &matched,
    const Zero_point_options &options)
{
    Zero_point out;
    out.band = "Gaia G";
    out.color_pivot = options.color_pivot;
    out.limit_snr = options.limit_snr;
    out.limiting_mag = std::nan("");

    std::vector<Scale_star> candidates;
    for (const Star_residual &pair : matched) {
        const Source &s = sources[static_cast<std::size_t>(pair.source)];
        const Reference_star &star =
            stars[static_cast<std::size_t>(pair.star)];
        if ((s.flags & k_unfit_source) != 0 ||
            (star.flags & k_unfit_star) != 0 || !(s.flux > 0.0) ||
            !(s.sigma_flux > 0.0) || !std::isfinite(s.flux) ||
            !std::isfinite(s.sigma_flux) || !std::isfinite(star.g_mag) ||
            !std::isfinite(star.bp_mag) || !std::isfinite(star.rp_mag) ||
            s.flux < options.min_snr * s.sigma_flux) {
            continue;
        }
        Star_magnitude entry;
        entry.source = pair.source;
        entry.star = pair.star;
        entry.color = star.bp_mag - star.rp_mag;
        entry.sigma_mag = k_mag_per_relative * s.sigma_flux / s.flux;
        Scale_star c;
        c.at = out.stars.size();
        c.y = star.g_mag + 2.5 * std::log10(s.flux);
        c.color = entry.color - options.color_pivot;
        c.sigma = entry.sigma_mag;
        c.g = star.g_mag;
        candidates.push_back(c);
        out.stars.push_back(entry);
    }
    out.stars_candidate = static_cast<int>(candidates.size());
    const int needed = std::max(options.min_stars, 3);
    if (out.stars_candidate < needed) {
        out.reason = text("only %.0f matched stars are clean, have colors "
            "and are bright enough, and %.0f are needed",
            out.stars_candidate, needed);
        return out;
    }

    // The fit: a zero point alone at first, from the median, so no star
    // far off steers it; then weighted least squares with stars beyond
    // their expected error set aside, until the set stops changing.
    std::vector<double> all_y;
    for (const Scale_star &c : candidates) {
        all_y.push_back(c.y);
    }
    double zero = percentile(all_y, 0.5);
    double slope = 0.0;
    double sigma_zero = 0.0;
    double sigma_slope = 0.0;
    bool with_color = false;
    std::vector<double> first_residual;
    std::vector<double> first_sigma;
    for (const Scale_star &c : candidates) {
        first_residual.push_back(c.y - zero);
        first_sigma.push_back(c.sigma);
    }
    double unexplained = std::max(options.floor_mag,
        unexplained_scatter(first_residual, first_sigma));
    std::vector<char> in(candidates.size(), 0);
    std::vector<char> last;
    // The scatter the last fit was weighted with.
    double weighted_with = -1.0;
    for (int round = 0; round < options.max_rounds; ++round) {
        std::vector<double> colors;
        int count = 0;
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            const Scale_star &c = candidates[i];
            const double residual = c.y - zero - slope * c.color;
            in[i] = std::fabs(residual) <=
                options.clip * std::hypot(c.sigma, unexplained);
            if (in[i]) {
                ++count;
                colors.push_back(c.color);
            }
        }
        out.rounds = round + 1;
        if (count < needed) {
            out.reason = text("only %.0f of %.0f stars agree on a zero "
                "point, and %.0f are needed", count, out.stars_candidate,
                needed);
            return out;
        }
        // Done when the same stars would be fitted with the same weights.
        if (round > 0 && in == last &&
            std::fabs(unexplained - weighted_with) <= 1.0e-4) {
            break;
        }
        last = in;
        weighted_with = unexplained;
        const double span =
            percentile(colors, 0.95) - percentile(colors, 0.05);
        with_color = count >= options.min_stars_color &&
            span >= options.min_color_span;
        if (!with_color) {
            out.color_reason = count < options.min_stars_color ?
                text("%.0f stars are too few to tell a color term from "
                "scatter; %.0f are needed", count,
                options.min_stars_color) :
                text("the stars span only %.2f magnitude of color, and "
                "%.2f is needed", span, options.min_color_span);
        } else {
            out.color_reason.clear();
        }
        // Weighted sums for y = zero + slope * color.
        double sw = 0.0;
        double sx = 0.0;
        double sy = 0.0;
        double sxx = 0.0;
        double sxy = 0.0;
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            if (!in[i]) {
                continue;
            }
            const Scale_star &c = candidates[i];
            const double w =
                1.0 / (c.sigma * c.sigma + unexplained * unexplained);
            sw += w;
            sx += w * c.color;
            sy += w * c.y;
            sxx += w * c.color * c.color;
            sxy += w * c.color * c.y;
        }
        const double det = sw * sxx - sx * sx;
        if (with_color && det > 0.0) {
            zero = (sxx * sy - sx * sxy) / det;
            slope = (sw * sxy - sx * sy) / det;
            sigma_zero = std::sqrt(sxx / det);
            sigma_slope = std::sqrt(sw / det);
        } else {
            with_color = false;
            zero = sy / sw;
            slope = 0.0;
            sigma_zero = std::sqrt(1.0 / sw);
            sigma_slope = 0.0;
        }
        std::vector<double> residual;
        std::vector<double> sigma;
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            if (in[i]) {
                const Scale_star &c = candidates[i];
                residual.push_back(c.y - zero - slope * c.color);
                sigma.push_back(c.sigma);
            }
        }
        unexplained = std::max(options.floor_mag,
            unexplained_scatter(residual, sigma));
    }

    out.fitted = true;
    out.zero_point = zero;
    out.sigma_zero_point = sigma_zero;
    out.color_term = slope;
    out.sigma_color_term = sigma_slope;
    out.color_fitted = with_color;
    out.unexplained_mag = unexplained;
    double sum = 0.0;
    std::vector<double> colors;
    out.faintest_used = -1.0e9;
    out.brightest_used = 1.0e9;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const Scale_star &c = candidates[i];
        Star_magnitude &entry = out.stars[c.at];
        entry.d_mag = c.y - zero - slope * c.color;
        entry.used = in[i] != 0;
        if (entry.used) {
            sum += entry.d_mag * entry.d_mag;
            out.stars_used += 1;
            colors.push_back(entry.color);
            out.faintest_used = std::max(out.faintest_used, c.g);
            out.brightest_used = std::min(out.brightest_used, c.g);
        }
    }
    out.rms_mag = std::sqrt(sum / out.stars_used);
    out.color_low = percentile(colors, 0.05);
    out.color_high = percentile(colors, 0.95);

    // The limiting magnitude, from the flux uncertainty of sources faint
    // enough that the sky sets it: those under 10 times their own
    // uncertainty, whatever they are matched to.
    std::vector<double> faint;
    for (const Source &s : sources) {
        if ((s.flags & k_unfit_source) == 0 && s.flux > 0.0 &&
            s.sigma_flux > 0.0 && std::isfinite(s.flux) &&
            std::isfinite(s.sigma_flux) && s.flux < 10.0 * s.sigma_flux) {
            faint.push_back(s.sigma_flux);
        }
    }
    if (faint.size() >= 5) {
        out.faint_sigma_flux = percentile(faint, 0.5);
        out.limiting_mag = zero - 2.5 *
            std::log10(options.limit_snr * out.faint_sigma_flux);
    }
    return out;
}

// Applies the zero point and color term to the flux (camera units).
// `color` is BP - RP. Both results are not-a-number when the scale was
// not fitted or the flux is not above 0.
Magnitude
magnitude_of(const Zero_point &zero, double flux, double sigma_flux,
    double color)
{
    Magnitude m;
    if (!zero.fitted || !(flux > 0.0) || !std::isfinite(flux)) {
        m.mag = std::nan("");
        m.sigma = std::nan("");
        return m;
    }
    const double shift = color - zero.color_pivot;
    m.mag = zero.zero_point - 2.5 * std::log10(flux) +
        zero.color_term * shift;
    const double own = k_mag_per_relative * sigma_flux / flux;
    m.sigma = std::sqrt(own * own +
        zero.sigma_zero_point * zero.sigma_zero_point +
        shift * shift * zero.sigma_color_term * zero.sigma_color_term);
    return m;
}

// The OBJ keywords of the scale; none when it was not fitted. The limiting
// magnitude's 2 cards are left out when it is not finite.
std::vector<Card>
zero_point_cards(const Zero_point &zero)
{
    std::vector<Card> cards;
    if (!zero.fitted) {
        return cards;
    }
    Card band;
    band.key = "OBJZPBND";
    band.value = zero.band;
    band.comment = "catalog band of the brightness scale";
    band.is_string = true;
    cards.push_back(band);
    cards.push_back(number_card("OBJZP", zero.zero_point,
        "mag = OBJZP - 2.5 log10(flux) at OBJZPCOL"));
    cards.push_back(number_card("OBJZPERR", zero.sigma_zero_point,
        "its uncertainty"));
    cards.push_back(number_card("OBJZPCOL", zero.color_pivot,
        "BP-RP the zero point is stated at"));
    cards.push_back(number_card("OBJCTERM", zero.color_term,
        "added per mag of (BP-RP - OBJZPCOL)"));
    cards.push_back(number_card("OBJCTERR", zero.sigma_color_term,
        "its uncertainty; 0 if not fitted"));
    Card count;
    count.key = "OBJZPN";
    count.value = std::to_string(zero.stars_used);
    count.comment = "stars the brightness scale was fitted to";
    cards.push_back(count);
    cards.push_back(number_card("OBJZPRMS", zero.rms_mag,
        "their scatter, mag"));
    cards.push_back(number_card("OBJZPUNX", zero.unexplained_mag,
        "scatter beyond their flux errors, mag"));
    if (std::isfinite(zero.limiting_mag)) {
        cards.push_back(number_card("OBJLIMAG", zero.limiting_mag,
            "limiting magnitude at OBJLIMSN sigma"));
        cards.push_back(number_card("OBJLIMSN", zero.limit_snr, ""));
    }
    return cards;
}

// True for 1 of the 11 keywords of the scale.
bool
is_zero_point_key(const std::string &key)
{
    static const char *k_keys[] = {"OBJZPBND", "OBJZP", "OBJZPERR",
        "OBJZPCOL", "OBJCTERM", "OBJCTERR", "OBJZPN", "OBJZPRMS",
        "OBJZPUNX", "OBJLIMAG", "OBJLIMSN"};
    for (const char *k : k_keys) {
        if (key == k) {
            return true;
        }
    }
    return false;
}

}  // namespace objectica
