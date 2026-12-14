// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          error_model_test.cpp
// Purpose:       Tests of the error model: a known factor and floor
//                recovered from invented residuals, claims that are right
//                left alone, claims that are too large not shrunk, and the
//                cases with too little to go on.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cmath>
#include <random>
#include <string>
#include <vector>

#include "error_model.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

struct Sample {
    std::vector<double> residual;
    std::vector<double> claimed;
};

// Claims from 0.01 to 1, spread evenly in the logarithm, and errors drawn
// from (scale x claim)^2 + floor^2. `wild` of them are far off.
Sample
make_sample(unsigned seed, int count, double scale, double floor, int wild)
{
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::normal_distribution<double> normal(0.0, 1.0);
    Sample s;
    for (int i = 0; i < count; ++i) {
        const double claim = std::pow(10.0, -2.0 + 2.0 * unit(rng));
        s.claimed.push_back(claim);
        s.residual.push_back(std::hypot(scale * claim, floor) * normal(rng));
    }
    for (int i = 0; i < wild && i < count; ++i) {
        s.residual[static_cast<std::size_t>(i * (count / wild))] = 50.0;
    }
    return s;
}

// Claims that are right give a ratio of 1 and are left nearly alone.
void
test_right_claims()
{
    const Sample s = make_sample(1, 5000, 1.0, 0.0, 0);
    const Error_model got = fit_error_model(s.residual, s.claimed,
        Error_model_options());
    test::check(got.checked && got.count == 5000, "checked");
    test::check(std::fabs(got.ratio_before - 1.0) < 0.05,
        "claims that are right give a ratio of 1, got " +
        std::to_string(got.ratio_before));
    test::check(got.scale < 1.06 && got.floor < 0.006,
        "and are left nearly alone, got " + std::to_string(got.scale) +
        " and " + std::to_string(got.floor));
    test::check(std::fabs(got.apply(0.5) - 0.5) < 0.03,
        "a claim of 0.5 stays near 0.5");
}

// Errors of 1.5 times the claim with a floor of 0.05 give that factor and floor
// back and a ratio of 1 afterwards. A floor alone is found as one, and 200 wild
// residuals in 8000 change the result little.
void
test_factor_and_floor()
{
    const Sample s = make_sample(2, 8000, 1.5, 0.05, 0);
    const Error_model got = fit_error_model(s.residual, s.claimed,
        Error_model_options());
    test::check(std::fabs(got.scale - 1.5) < 0.1,
        "a factor of 1.5 is found, got " + std::to_string(got.scale));
    test::check(std::fabs(got.floor - 0.05) < 0.008,
        "with a floor of 0.05, got " + std::to_string(got.floor));
    test::check(got.ratio_before > 1.6 &&
        std::fabs(got.ratio_after - 1.0) < 0.06,
        "the model brings the ratio to 1, got " +
        std::to_string(got.ratio_after));
    test::check(std::fabs(got.apply(0.01) - std::hypot(0.015, got.floor)) <
        0.002 && got.apply(1.0) > 1.4, "apply follows the model");

    // A floor alone.
    const Sample f = make_sample(3, 8000, 1.0, 0.1, 0);
    const Error_model floor_only = fit_error_model(f.residual, f.claimed,
        Error_model_options());
    test::check(floor_only.scale < 1.08 &&
        std::fabs(floor_only.floor - 0.1) < 0.012,
        "a floor alone: " + std::to_string(floor_only.scale) + " and " +
        std::to_string(floor_only.floor));

    // Residuals far off do not set the spread.
    const Sample w = make_sample(2, 8000, 1.5, 0.05, 200);
    const Error_model wild = fit_error_model(w.residual, w.claimed,
        Error_model_options());
    test::check(std::fabs(wild.scale - 1.5) < 0.15 &&
        std::fabs(wild.floor - 0.05) < 0.012,
        "200 wild residuals in 8000 change little, got " +
        std::to_string(wild.scale) + " and " + std::to_string(wild.floor));
}

// Claims twice too large are not shrunk, and no floor is invented.
void
test_never_shrinks()
{
    const Sample s = make_sample(4, 5000, 0.5, 0.0, 0);
    const Error_model got = fit_error_model(s.residual, s.claimed,
        Error_model_options());
    test::check(got.scale == 1.0 && std::fabs(got.fitted_scale - 0.5) < 0.05,
        "the factor found is 0.5 and the one applied is 1, got " +
        std::to_string(got.fitted_scale));
    test::check(got.floor < 0.01 && got.ratio_after < 0.6,
        "no floor is added to claims already too large, got " +
        std::to_string(got.floor));

    // Too large for faint stars, too small for bright ones: the factor
    // stays at 1 and the floor still covers the bright ones.
    const Sample mixed = make_sample(5, 8000, 0.7, 0.05, 0);
    const Error_model m = fit_error_model(mixed.residual, mixed.claimed,
        Error_model_options());
    test::check(m.scale == 1.0 && m.fitted_scale < 0.8 && m.floor > 0.0 &&
        m.floor < 0.05, "a small factor with a floor: factor 1 and a "
        "smaller floor, got " + std::to_string(m.floor));
    // The smallest claims, where the floor matters, are covered.
    std::vector<double> small_residual;
    std::vector<double> small_claim;
    for (std::size_t i = 0; i < mixed.claimed.size(); ++i) {
        if (mixed.claimed[i] < 0.03) {
            small_residual.push_back(mixed.residual[i]);
            small_claim.push_back(m.apply(mixed.claimed[i]));
        }
    }
    const Error_model after = fit_error_model(small_residual, small_claim,
        Error_model_options());
    test::check(after.ratio_before < 1.1,
        "and the smallest claims are not left too small, got " +
        std::to_string(after.ratio_before));
}

// No residuals, or only 7, give a model that is not checked and leaves claims
// alone, with the reason. 40 give a factor and no floor, and claims of 0 or
// less and residuals that are no number are left out of the count.
void
test_too_little()
{
    Error_model got = fit_error_model({}, {}, Error_model_options());
    test::check(!got.checked && got.scale == 1.0 && got.floor == 0.0 &&
        !got.reason.empty(), "nothing: not checked, claims untouched");
    const Sample few = make_sample(6, 7, 3.0, 0.0, 0);
    got = fit_error_model(few.residual, few.claimed, Error_model_options());
    test::check(!got.checked &&
        got.reason.find("only 7") != std::string::npos,
        "7 residuals: " + got.reason);

    // Enough for a factor, too few to tell a floor from it.
    const Sample some = make_sample(7, 40, 2.0, 0.0, 0);
    got = fit_error_model(some.residual, some.claimed,
        Error_model_options());
    test::check(got.checked && got.floor == 0.0 && got.scale > 1.3 &&
        got.scale < 3.0, "40 residuals: a factor alone, got " +
        std::to_string(got.scale));

    // Claims of 0 and values that are no number are left out.
    Sample odd = make_sample(8, 200, 1.0, 0.0, 0);
    odd.claimed[3] = 0.0;
    odd.claimed[4] = -1.0;
    odd.residual[5] = std::nan("");
    got = fit_error_model(odd.residual, odd.claimed, Error_model_options());
    test::check(got.checked && got.count == 197, "unusable entries are "
        "left out, got " + std::to_string(got.count));
}

}  // namespace

// Runs the error model tests on samples drawn with fixed seeds. Takes no
// arguments.
int
main()
{
    test_right_claims();
    test_factor_and_floor();
    test_never_shrinks();
    test_too_little();
    return test::test_result();
}
