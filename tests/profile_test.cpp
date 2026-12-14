// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/profile_test.cpp
// Purpose:       Tests the star profiles: total light of 1, width,
//                elongation and angle there and back, slopes against
//                finite differences, and the mean over a pixel against a
//                fine grid.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <stdexcept>
#include <string>

#include "profile.hpp"
#include "test_util.hpp"

namespace {

using namespace objectica;

const Profile_family k_families[2] = {Profile_family::Moffat,
    Profile_family::Gaussian};

// Both profiles summed over a square of 601 pixels a side must hold a total
// light of 1, to 2 parts in 10000.
void
test_total_light()
{
    for (Profile_family family : k_families) {
        const Shape s = make_shape(family, 5.0, 1.4, 35.0, 3.5);
        double sum = 0.0;
        for (int y = -300; y <= 300; ++y) {
            for (int x = -300; x <= 300; ++x) {
                sum += profile_at(family, s, x, y).value;
            }
        }
        // A Moffat of exponent 3.5 keeps a little light beyond any radius;
        // within 300 pixels the shortfall is under 1 part in 10000.
        test::check(std::fabs(sum - 1.0) < 2.0e-4,
            profile_family_name(family) + ": total light is 1, got " +
            std::to_string(sum));
    }
}

// A shape made from a width, elongation and angle must describe itself with
// the same values, and fall to half its peak half a width out along each
// axis. A round star has a = c and b = 0; an elongation below 1, a form not
// positive definite, and a Moffat exponent of 1 are refused.
void
test_width_there_and_back()
{
    for (Profile_family family : k_families) {
        const Shape s = make_shape(family, 6.0, 1.5, 110.0, 2.8);
        const Shape_description d = describe_shape(family, s);
        const std::string name = profile_family_name(family);
        test::check(std::fabs(d.fwhm_major - 6.0) < 1e-9, name + ": major");
        test::check(std::fabs(d.fwhm_minor - 4.0) < 1e-9, name + ": minor");
        test::check(std::fabs(d.elongation - 1.5) < 1e-9,
            name + ": elongation");
        test::check(std::fabs(d.angle_deg - 110.0) < 1e-7, name + ": angle");

        // Half the peak lies half a width from the center along each axis.
        const double t = 110.0 * 3.14159265358979323846 / 180.0;
        const double peak = profile_at(family, s, 0.0, 0.0).value;
        const double on_major =
            profile_at(family, s, 3.0 * std::cos(t), 3.0 * std::sin(t)).value;
        const double on_minor =
            profile_at(family, s, -2.0 * std::sin(t), 2.0 * std::cos(t)).value;
        test::check(std::fabs(on_major / peak - 0.5) < 1e-9,
            name + ": half maximum along the major axis");
        test::check(std::fabs(on_minor / peak - 0.5) < 1e-9,
            name + ": half maximum along the minor axis");
    }
    const Shape round = make_shape(Profile_family::Moffat, 5.0, 1.0, 0.0, 3.0);
    test::check(std::fabs(round.a - round.c) < 1e-12 &&
        std::fabs(round.b) < 1e-12, "a round star has a = c and b = 0");

    bool threw = false;
    try {
        make_shape(Profile_family::Moffat, 5.0, 0.8, 0.0, 3.0);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "an elongation below 1 is refused");

    Shape bad;
    bad.a = 1.0;
    bad.b = 2.0;
    bad.c = 1.0;
    test::check(!bad.valid(Profile_family::Gaussian),
        "a form that is not positive definite is not a shape");
    Shape flat = make_shape(Profile_family::Moffat, 5.0, 1.0, 0.0, 3.0);
    flat.beta = 1.0;
    test::check(!flat.valid(Profile_family::Moffat) &&
        flat.valid(Profile_family::Gaussian),
        "a Moffat exponent of 1 is refused, and ignored for a Gaussian");
}

// Every slope against a centered finite difference.
void
test_slopes()
{
    for (Profile_family family : k_families) {
        for (int fine = 0; fine < 2; ++fine) {
            const Shape s = make_shape(family, 5.0, 1.3, 25.0, 3.2);
            const double dx = 1.7;
            const double dy = -0.9;
            const Profile_point p =
                profile_over_pixel(family, s, dx, dy, fine != 0);
            const double h = 1e-5;
            const auto value = [&](const Shape &shape, double x, double y) {
                return profile_over_pixel(family, shape, x, y,
                    fine != 0).value;
            };
            const auto slope = [&](int which) {
                Shape up = s;
                Shape down = s;
                double *fields_up[4] = {&up.a, &up.b, &up.c, &up.beta};
                double *fields_down[4] = {&down.a, &down.b, &down.c,
                    &down.beta};
                *fields_up[which] += h;
                *fields_down[which] -= h;
                return (value(up, dx, dy) - value(down, dx, dy)) / (2.0 * h);
            };
            const double want[7] = {
                (value(s, dx + h, dy) - value(s, dx - h, dy)) / (2.0 * h),
                (value(s, dx, dy + h) - value(s, dx, dy - h)) / (2.0 * h),
                slope(0), slope(1), slope(2),
                family == Profile_family::Moffat ? slope(3) : 0.0, 0.0};
            const double got[7] = {p.d_dx, p.d_dy, p.d_a, p.d_b, p.d_c,
                p.d_beta, 0.0};
            const char *names[6] = {"dx", "dy", "a", "b", "c", "beta"};
            for (int i = 0; i < 6; ++i) {
                const double scale = std::max(std::fabs(want[i]), 1e-6);
                test::check(std::fabs(got[i] - want[i]) / scale < 1e-5,
                    profile_family_name(family) + (fine ? ", over a pixel" :
                    ", at a point") + ": slope in " + names[i] + ", got " +
                    std::to_string(got[i]) + " want " +
                    std::to_string(want[i]));
            }
        }
    }
}

// The 3 x 3 mean over a pixel against a 40 x 40 grid, for a star narrower
// than any real one is expected to be.
void
test_mean_over_pixel()
{
    for (Profile_family family : k_families) {
        const Shape s = make_shape(family, 3.0, 1.2, 60.0, 3.0);
        double worst = 0.0;
        const double peak = profile_at(family, s, 0.0, 0.0).value;
        for (double dx : {0.0, 0.3, 1.0, 2.5}) {
            for (double dy : {0.0, -0.4, 1.5}) {
                double brute = 0.0;
                const int n = 40;
                for (int j = 0; j < n; ++j) {
                    for (int i = 0; i < n; ++i) {
                        brute += profile_at(family, s,
                            dx - 0.5 + (i + 0.5) / n,
                            dy - 0.5 + (j + 0.5) / n).value;
                    }
                }
                brute /= n * n;
                const double fast =
                    profile_over_pixel(family, s, dx, dy, true).value;
                worst = std::max(worst, std::fabs(fast - brute) / peak);
            }
        }
        test::check(worst < 2.0e-4, profile_family_name(family) +
            ": mean over a pixel within 2 parts in 10000 of the peak, "
            "worst " + std::to_string(worst));
    }
}

}  // namespace

// Runs the profile tests: total light, widths, slopes, and the mean over a
// pixel.
int
main()
{
    test_total_light();
    test_width_there_and_back();
    test_slopes();
    test_mean_over_pixel();
    return test::test_result();
}
