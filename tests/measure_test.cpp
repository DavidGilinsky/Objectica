// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/measure_test.cpp
// Purpose:       Tests the measurement of every source on a synthetic frame
//                with stars and trails of known position, flux and length:
//                positions and their uncertainties, the aperture sum, the
//                trailed model, the flags, and the source table written
//                and read back.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "background.hpp"
#include "detection.hpp"
#include "find.hpp"
#include "fit.hpp"
#include "measure.hpp"
#include "psf_field.hpp"
#include "synth_frame.hpp"
#include "test_util.hpp"

namespace {

using namespace objectica;

struct Scene {
    synth::Options options;
    std::vector<synth::Star> stars;
    std::vector<synth::Star> trails;
    Image frame;
    std::optional<Cfa_layout> layout;
    std::vector<std::uint8_t> bad;
    Detection_image detection;
    Background background;
    Find_result found;

    // The frame as the fits see it: pixels, mosaic layout, the bad pixel
    // map when there is one, a saturation level of 65535, detection image,
    // background and gain.
    Frame_view
    view() const
    {
        return make_frame_view(frame, &*layout,
            bad.empty() ? nullptr : &bad, 65535.0f, detection, background,
            options.gain);
    }
};

// 144 round stars 5.5 pixels wide on a grid, in 3 brightnesses, and
// between them 5 trails 20 pixels long at 40 degrees and 1 streak 400
// pixels long.
void
build(Scene &s)
{
    s.options.width = 1280;
    s.options.height = 1280;
    s.options.beta = 3.5;
    std::mt19937_64 rng(21);
    std::uniform_real_distribution<double> shift(-1.0, 1.0);
    const double fluxes[3] = {3.0e4, 1.0e5, 4.0e5};
    for (int j = 0; j < 12; ++j) {
        for (int i = 0; i < 12; ++i) {
            synth::Star star;
            star.x = 70.0 + 100.0 * i + shift(rng);
            star.y = 70.0 + 100.0 * j + shift(rng);
            star.flux = fluxes[(i + j) % 3];
            s.stars.push_back(star);
        }
    }
    for (int k = 0; k < 5; ++k) {
        synth::Star trail;
        trail.x = 220.3 + 200.0 * k;
        trail.y = 320.6 + 100.0 * k;
        trail.flux = 1.0e6;
        trail.trail_length = 20.0;
        trail.trail_angle_deg = 40.0;
        s.trails.push_back(trail);
    }
    synth::Star streak;
    streak.x = 640.0;
    streak.y = 1020.0;
    streak.flux = 2.0e7;
    streak.trail_length = 400.0;
    streak.trail_angle_deg = 2.0;
    std::vector<synth::Star> all = s.stars;
    all.insert(all.end(), s.trails.begin(), s.trails.end());
    all.push_back(streak);
    s.frame = synth::make_frame(s.options, all);
}

// Runs the stages before measuring on the scene's frame: the RGGB layout,
// the detection image, the background and the sources found.
void
prepare(Scene &s)
{
    s.layout = make_cfa_layout("RGGB", 0, 0, false, s.options.height);
    s.detection = make_detection_image(s.frame, &*s.layout,
        s.bad.empty() ? nullptr : &s.bad, 65535.0f);
    s.background =
        estimate_background(s.detection.image, &s.detection.flags, {});
    s.found = find_sources(s.detection, s.background, {});
}

// The source closest to (x, y) and closer than `reach` pixels, or nullptr.
const Source *
nearest(const std::vector<Source> &sources, double x, double y, double reach)
{
    const Source *best = nullptr;
    double best_d = reach;
    for (const Source &s : sources) {
        const double d = std::hypot(s.x - x, s.y - y);
        if (d < best_d) {
            best_d = d;
            best = &s;
        }
    }
    return best;
}

// Measures the built scene. All 144 stars must be measured with positions
// scattering by what is claimed, fitted flux within 1% and aperture flux
// within 2% of the profile's share; the 5 short trails must come out as
// trails of the right length, direction, middle and flux; no star may be
// called a trail, and no trail longer than 40 star widths reported.
void
test_stars_and_trails()
{
    Scene s;
    build(s);
    prepare(s);
    const Frame_view view = s.view();
    const Psf_field psf = measure_psf(view, s.found.sources, {});
    const Measure_result r =
        measure_sources(view, s.found.sources, psf, {});
    test::check_eq(r.sources.size(), s.found.sources.size(),
        "one measured source per source found, in order");

    // The stars: where they are, how well, and how bright.
    int seen = 0;
    int flagged = 0;
    double zz = 0.0;
    double flux_ratio = 0.0;
    double aperture_ratio = 0.0;
    double aperture_z = 0.0;
    // The share of a round Moffat's light within the aperture's radius of
    // 2 widths: 1 - (1 + r^2 / alpha^2)^(1 - beta).
    const double alpha =
        5.5 / (2.0 * std::sqrt(std::pow(2.0, 1.0 / 3.5) - 1.0));
    const double within =
        1.0 - std::pow(1.0 + std::pow(11.0 / alpha, 2), 1.0 - 3.5);
    for (const synth::Star &star : s.stars) {
        const Source *m = nearest(r.sources, star.x, star.y, 3.0);
        if (m == nullptr) {
            continue;
        }
        ++seen;
        flagged += m->flags != 0;
        zz += std::pow((m->x - star.x) / m->sigma_x, 2) +
            std::pow((m->y - star.y) / m->sigma_y, 2);
        flux_ratio += m->flux / star.flux;
        aperture_ratio += m->aperture_flux / (within * star.flux);
        aperture_z += std::pow(
            (m->aperture_flux - within * star.flux) / m->sigma_aperture, 2);
    }
    test::check_eq(seen, 144, "all 144 stars measured");
    test::check(flagged <= 3, "stars carry no flags, but for " +
        std::to_string(flagged));
    const double z = std::sqrt(zz / (2.0 * seen));
    test::check(z > 0.85 && z < 1.2, "star positions scatter by what is "
        "claimed, ratio " + std::to_string(z));
    test::check(std::fabs(flux_ratio / seen - 1.0) < 0.01,
        "fitted flux within 1%, ratio " + std::to_string(flux_ratio / seen));
    test::check(std::fabs(aperture_ratio / seen - 1.0) < 0.02,
        "aperture flux is the share of the profile inside it, within 2%, "
        "ratio " + std::to_string(aperture_ratio / seen));
    const double az = std::sqrt(aperture_z / seen);
    test::check(az > 0.7 && az < 1.5, "aperture flux scatters by about "
        "what is claimed, ratio " + std::to_string(az));

    // Brighter stars were checked with their shape free and agree with
    // the frame's.
    test::check(r.shape_checked >= 96, "the 96 brighter stars were checked "
        "with the shape free, got " + std::to_string(r.shape_checked));

    // The 5 short trails: flagged, with length, direction and middle.
    int trails = 0;
    for (const synth::Star &trail : s.trails) {
        const Source *m = nearest(r.sources, trail.x, trail.y, 4.0);
        if (m == nullptr || (m->flags & k_src_trailed) == 0) {
            continue;
        }
        ++trails;
        test::check(std::fabs(m->trail_length - 20.0) < 1.0,
            "trail length 20, got " + std::to_string(m->trail_length));
        test::check(std::fabs(m->trail_angle_deg - 40.0) < 2.0,
            "trail direction 40, got " + std::to_string(m->trail_angle_deg));
        test::check(std::hypot(m->x - trail.x, m->y - trail.y) < 0.2,
            "the middle of the trail within 0.2 pixel, off by " +
            std::to_string(std::hypot(m->x - trail.x, m->y - trail.y)));
        test::check(std::fabs(m->flux / trail.flux - 1.0) < 0.03,
            "trail flux within 3%, ratio " +
            std::to_string(m->flux / trail.flux));
    }
    test::check_eq(trails, 5, "all 5 short trails found as trails");

    // No star is called a trail, and the long streak is not fitted as one.
    int false_trails = 0;
    double longest = 0.0;
    for (const Source &m : r.sources) {
        if ((m.flags & k_src_trailed) == 0) {
            continue;
        }
        longest = std::max(longest, m.trail_length);
        bool real = false;
        for (const synth::Star &trail : s.trails) {
            real = real || std::hypot(m.x - trail.x, m.y - trail.y) < 4.0;
        }
        // Pieces of the long streak may fit a short trail; stars may not.
        const bool on_streak = std::fabs(m.y - 1020.0) < 20.0;
        false_trails += !real && !on_streak;
    }
    test::check_eq(false_trails, 0, "no star is called a trail");
    test::check(longest <= 40.0 * 5.6, "no trail longer than 40 star "
        "widths is reported, longest " + std::to_string(longest));
    test::check_eq(r.measured + r.not_measured,
        static_cast<int>(r.sources.size()), "counts add up");
}

// A source whose pixels are all repaired cannot be measured: it keeps the
// position it was found at and says so.
void
test_not_measured()
{
    Scene s;
    build(s);
    s.bad.assign(s.frame.pixels.size(), 0);
    const synth::Star &victim = s.stars[40];
    for (long y = -20; y <= 20; ++y) {
        for (long x = -20; x <= 20; ++x) {
            const long px = std::lround(victim.x) + x;
            const long py = std::lround(victim.y) + y;
            s.bad[static_cast<std::size_t>(py * s.options.width + px)] = 1;
        }
    }
    prepare(s);
    const Frame_view view = s.view();
    const Psf_field psf = measure_psf(view, s.found.sources, {});
    const Measure_result r =
        measure_sources(view, s.found.sources, psf, {});
    const Source *m = nearest(r.sources, victim.x, victim.y, 3.0);
    test::check(m != nullptr, "the star with repaired pixels is listed");
    if (m != nullptr) {
        test::check((m->flags & k_src_not_measured) != 0,
            "and flagged as not measured");
        test::check((m->flags & k_src_bad) != 0, "and as holding repaired "
            "pixels");
        test::check((m->flags & k_src_aperture_partial) != 0,
            "and its aperture as incomplete");
        test::check(m->sigma_x == 0.0 && m->flux == 0.0,
            "with no flux or uncertainty claimed");
    }
    test::check(r.not_measured >= 1 &&
        r.failures[static_cast<int>(Fit_failure::TooFewPixels)] >= 1,
        "the reason is counted");

    bool threw = false;
    try {
        Psf_field other = psf;
        other.width = 99;
        measure_sources(view, s.found.sources, other, {});
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a star profile of another frame is refused");
}

// 3 sources written as a SOURCES table and read back must return every value
// unchanged, with the frame's cards and the extra card in the primary
// header, x as a real column in pixels and flags as a whole-number column.
// A table missing a column and a missing file must be refused.
void
test_table()
{
    std::vector<Source> sources(3);
    for (int i = 0; i < 3; ++i) {
        Source &s = sources[static_cast<std::size_t>(i)];
        s.x = 100.125 + i;
        s.y = 2000.5 - i;
        s.sigma_x = 0.01 * (i + 1);
        s.sigma_y = 0.02 * (i + 1);
        s.rho = -0.1 * i;
        s.flux = 12345.678 * (i + 1);
        s.sigma_flux = 12.5;
        s.aperture_flux = 12000.0;
        s.sigma_aperture = 30.0;
        s.aperture_radius = 9.5;
        s.peak_snr = 55.5;
        s.fwhm = 4.77;
        s.elongation = 1.1;
        s.angle_deg = 77.0;
        s.trail_length = i == 2 ? 20.0 : 0.0;
        s.trail_angle_deg = i == 2 ? 40.0 : 0.0;
        s.chi2 = 1.01;
        s.pixels = 300 + i;
        s.flags = static_cast<std::uint16_t>(i == 2 ? 16 + 128 : 0);
    }
    Header frame_header;
    Card date;
    date.key = "DATE-OBS";
    date.value = "2026-01-02T03:04:05.678";
    date.is_string = true;
    frame_header.add(date);
    Card family;
    family.key = "OBJPSF";
    family.value = "Moffat";
    family.is_string = true;

    const std::string path = "measure_test_sources.fits";
    write_fits_table(path, frame_header, {family}, {"a history line"},
        sources_to_table(sources));
    Header primary;
    const Fits_table table = read_fits_table(path, "SOURCES", primary);
    const std::vector<Source> back = sources_from_table(table);
    std::remove(path.c_str());

    test::check_eq(back.size(), sources.size(), "table: 3 rows back");
    bool same = back.size() == sources.size();
    for (std::size_t i = 0; same && i < sources.size(); ++i) {
        const Source &a = sources[i];
        const Source &b = back[i];
        same = a.x == b.x && a.y == b.y && a.sigma_x == b.sigma_x &&
            a.sigma_y == b.sigma_y && a.rho == b.rho && a.flux == b.flux &&
            a.sigma_flux == b.sigma_flux &&
            a.aperture_flux == b.aperture_flux &&
            a.sigma_aperture == b.sigma_aperture &&
            a.aperture_radius == b.aperture_radius &&
            a.peak_snr == b.peak_snr && a.fwhm == b.fwhm &&
            a.elongation == b.elongation && a.angle_deg == b.angle_deg &&
            a.trail_length == b.trail_length &&
            a.trail_angle_deg == b.trail_angle_deg && a.chi2 == b.chi2 &&
            a.pixels == b.pixels && a.flags == b.flags;
    }
    test::check(same, "table: every value comes back unchanged");
    test::check_eq(primary.text("DATE-OBS").value_or(""),
        std::string("2026-01-02T03:04:05.678"),
        "table: the frame's own cards are in the primary header");
    test::check_eq(primary.text("OBJPSF").value_or(""),
        std::string("Moffat"), "table: and the extra card");
    const Table_column *x = table.column("x");
    test::check(x != nullptr && x->unit == "pixel" && !x->integer,
        "table: x is a real column in pixels");
    const Table_column *flags = table.column("flags");
    test::check(flags != nullptr && flags->integer,
        "table: flags is a whole-number column");

    bool threw = false;
    try {
        Fits_table broken = table;
        broken.columns.erase(broken.columns.begin() + 2);
        sources_from_table(broken);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "table: a missing column is refused");

    threw = false;
    try {
        Header unused;
        read_fits_table("/no/such/table.fits", "SOURCES", unused);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "table: a missing file is refused");
}

}  // namespace

// Runs the measurement tests: stars and trails, a source that cannot be
// measured, and the source table.
int
main()
{
    test_stars_and_trails();
    test_not_measured();
    test_table();
    return test::test_result();
}
