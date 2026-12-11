// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          error_model.hpp
// Purpose:       How claimed uncertainties compare with errors actually
//                seen: from residuals whose truth is known, the factor the
//                claims must be multiplied by and the floor to add, so
//                that they describe the errors found.
// Created:       2026-12-11
// Last Modified: 2026-12-11
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <string>
#include <vector>

namespace objectica {

struct Error_model_options {
    // Fewer residuals than this and nothing is concluded.
    int min_count = 10;
    // With at least this many, a floor is told apart from a factor by
    // sorting the residuals into groups of like claimed uncertainty.
    int min_count_floor = 60;
    int groups = 8;
};

// The model: real error squared = (scale x claimed)^2 + floor^2.
struct Error_model {
    bool checked = false;
    std::string reason;         // when not checked, why
    // Never under 1: a claim that proves too large is left as it is,
    // since an understated error does harm and an overstated one does not.
    double scale = 1.0;
    double floor = 0.0;         // in the unit of the residuals
    double fitted_scale = 1.0;  // as found, before that rule
    int count = 0;
    // The spread of residual over uncertainty, 1 when the uncertainties
    // are right: with the claims as given, and with the model applied.
    double ratio_before = 0.0;
    double ratio_after = 0.0;

    // A claimed uncertainty as the model corrects it.
    double apply(double claimed) const;
};

// `residual[i]` is an error whose truth was known and `claimed[i]` the
// uncertainty stated for it; entries with a claim not above 0 are left
// out. The spreads are measured from medians, so a few residuals far off
// do not set them.
Error_model fit_error_model(const std::vector<double> &residual,
    const std::vector<double> &claimed, const Error_model_options &options);

}  // namespace objectica
