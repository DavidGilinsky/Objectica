// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          known_objects.hpp
// Purpose:       Known objects in solved frames: the predicted place of an
//                orbit at each frame of a sequence, the source that answers
//                to it, the residual (measured less predicted) resolved
//                along and across the motion, the test that a night's
//                candidates agree with each other, and the summary that
//                says what the residuals imply about the clock and about
//                the uncertainties claimed.
//
//                Units: angles on the sky in degrees, residuals and their
//                uncertainties in arcseconds, rates in arcseconds per
//                minute, position angles in degrees from north through
//                east, clock offsets in seconds.
//
//                Conventions. A residual in right ascension is multiplied
//                by the cosine of the predicted declination, so it is an
//                arc on the sky. "Along" is the component in the direction
//                of the predicted motion and "across" the component 90
//                degrees further round (position angle plus 90). A clock
//                offset is what must be ADDED to the frames' stated times
//                to put the object where it was measured: positive when
//                the object is ahead of its prediction.
//
//                Validity. Small-angle arithmetic on the tangent plane:
//                residuals of arcseconds, away from the poles. A place
//                within 1 arcminute of a pole is refused by match_known.
//
//                What this does not know: how wrong the orbit is. The
//                orbit file gives no covariance, so the prediction's own
//                uncertainty is 1 number the caller supplies
//                (Match_options::prediction_sigma_arcsec), taken as the
//                same for every object. Step 5 measured stage 2 against
//                JPL Horizons for 40 objects started from the MPC's file:
//                median 0.038 arcsecond, 39 of 40 within 0.1; that is
//                where the default comes from. An orbit worse than that
//                shows as a mean residual, not as noise.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <limits>
#include <vector>

#include "precise.hpp"
#include "screening.hpp"
#include "two_body.hpp"

namespace objectica {

// An object's predicted place at 1 frame, with its motion.
struct Known_prediction {
    Sky_prediction at;
    double rate_arcsec_per_min = std::numeric_limits<double>::quiet_NaN();
    double pa_deg = std::numeric_limits<double>::quiet_NaN();
    // False when the orbit could not be carried to this frame.
    bool done = false;
};

// The orbit carried once from its epoch and then from frame to frame.
// `now` holds the observer at each frame's mid-exposure and `later` the
// observer `minutes` after it; the motion is the arc between the 2 places.
// The frames may be in any order. A frame the ephemeris cannot reach is
// marked not done and the rest go on.
std::vector<Known_prediction> predict_for_frames(const Ephemeris &ephemeris,
    const Elements &elements, double h, double g,
    const std::vector<Precise_observer> &now,
    const std::vector<Precise_observer> &later, double minutes);

// One row of a solved frame's source table, as much as matching needs.
struct Known_source {
    double ra_deg = 0.0;
    double dec_deg = 0.0;
    double sigma_ra_arcsec = 0.0;   // total, on the sky
    double sigma_dec_arcsec = 0.0;
    bool on_star = false;           // a reference star lies on it
    // Its light is mixed with a neighbor's, it is saturated, or it touches
    // the frame's edge: a position not to be reported.
    bool spoiled = false;
};

struct Match_options {
    // A source answers to a prediction when it lies within `sigmas` times
    // the combined uncertainty of the 2, never less than the least radius
    // and never more than the largest. The ceiling is there because a
    // source whose fit went wrong can claim an uncertainty of arcminutes,
    // and would then answer to every prediction near it (seen on real
    // frames, 2026-12-12); a position that uncertain measures nothing.
    double least_radius_arcsec = 2.0;
    double largest_radius_arcsec = 6.0;
    double sigmas = 3.0;
    double prediction_sigma_arcsec = 0.1;
};

enum class Match_status {
    Found,          // 1 source inside, and nothing against it
    NotFound,       // none inside
    Crowded,        // more than 1 inside: which is the object is not known
    OnStar,         // the 1 inside has a reference star on it
    Spoiled         // the 1 inside is blended, saturated or on the edge
};

struct Residual {
    double ra_arcsec = 0.0;         // times cos(declination)
    double dec_arcsec = 0.0;
    double along_arcsec = 0.0;
    double across_arcsec = 0.0;
    double sigma_ra_arcsec = 0.0;   // the measurement's own
    double sigma_dec_arcsec = 0.0;
    double sigma_along_arcsec = 0.0;
    double sigma_across_arcsec = 0.0;
};

// Measured less predicted. The along and across uncertainties take the 2
// coordinates' errors as independent, since the source table holds no
// covariance. With a motion direction that is not finite the along and
// across parts are not-a-number.
Residual residual_of(double predicted_ra_deg, double predicted_dec_deg,
    double pa_deg, const Known_source &source);

struct Known_match {
    Match_status status = Match_status::NotFound;
    long row = -1;                  // the source, for every status but
                                    // NotFound; the nearest when Crowded
    int inside = 0;                 // how many sources answered
    double separation_arcsec = std::numeric_limits<double>::quiet_NaN();
    Residual residual;              // of `row`
};

// Throws std::domain_error for a predicted place that is not finite or
// within 1 arcminute of a pole, and for options that are not positive.
Known_match match_known(double predicted_ra_deg, double predicted_dec_deg,
    double pa_deg, const std::vector<Known_source> &sources,
    const Match_options &options);

// How many sources chance alone puts in a circle of the given radius on a
// frame of so many pixels at so many arcseconds a pixel that holds `count`
// sources spread evenly: count * pi * radius^2 / (the frame's area). Far
// below 1 it is the chance of a false answer. Sources are not spread
// evenly (they crowd toward the Milky Way and around galaxies), so this is
// a guide and not a probability. Throws std::domain_error unless the
// frame has an area and the radius is not under 0.
double chance_sources(long count, long width, long height,
    double arcsec_per_pixel, double radius_arcsec);

// One found position of an object, in the order of time.
struct Known_measurement {
    double minutes = 0.0;           // from any fixed instant
    double rate_arcsec_per_min = 0.0;
    Residual residual;
    bool kept = true;               // false once judge_track drops it
};

struct Track_options {
    // A candidate is dropped when either coordinate's residual is further
    // from the track's median than `sigmas` times its own uncertainty
    // combined with the track's scatter, and further than the floor.
    double sigmas = 3.0;
    double floor_arcsec = 0.5;
    int least = 3;                  // fewer than this cannot be judged
};

// Marks the candidates that disagree with the rest and returns how many.
// The scatter is 1.4826 times the median distance from the median, which a
// minority of wrong candidates cannot move. With fewer than `least`
// candidates nothing is dropped and -1 is returned: not judged.
int judge_track(std::vector<Known_measurement> &track,
    const Track_options &options);

// What 1 object's kept measurements say.
struct Object_summary {
    int count = 0;
    // Means weighted by the measurements' claimed uncertainties.
    double mean_ra_arcsec = std::numeric_limits<double>::quiet_NaN();
    double mean_dec_arcsec = std::numeric_limits<double>::quiet_NaN();
    double mean_along_arcsec = std::numeric_limits<double>::quiet_NaN();
    double mean_across_arcsec = std::numeric_limits<double>::quiet_NaN();
    // The uncertainty of the along mean from the measurements alone.
    double sigma_mean_along_arcsec =
        std::numeric_limits<double>::quiet_NaN();
    // Root mean square about the means; not-a-number with fewer than 2.
    double scatter_ra_arcsec = std::numeric_limits<double>::quiet_NaN();
    double scatter_dec_arcsec = std::numeric_limits<double>::quiet_NaN();
    // The sum, over both coordinates, of ((residual - mean) / sigma)^2 and
    // the degrees of freedom it has, 2 (count - 1).
    double chi2 = 0.0;
    int freedom = 0;
    double mean_rate_arcsec_per_min =
        std::numeric_limits<double>::quiet_NaN();
    // The clock offset the along mean implies, and its uncertainty with
    // the prediction's own added; not-a-number for an object at rest.
    double clock_s = std::numeric_limits<double>::quiet_NaN();
    double sigma_clock_s = std::numeric_limits<double>::quiet_NaN();
};

// The summary of 1 object's kept measurements. `prediction_sigma_arcsec`
// enters the clock offset's uncertainty only. With none kept the count is 0
// and the rest keep the defaults above.
Object_summary summarize_object(const std::vector<Known_measurement> &track,
    double prediction_sigma_arcsec);

struct Night_summary {
    int objects = 0;                // with at least 1 kept measurement
    int measurements = 0;
    // Means of the objects' means, each object weighted by its own
    // uncertainty with the prediction's added, and their scatter from
    // object to object (not-a-number with fewer than 2).
    double mean_ra_arcsec = std::numeric_limits<double>::quiet_NaN();
    double mean_dec_arcsec = std::numeric_limits<double>::quiet_NaN();
    double between_ra_arcsec = std::numeric_limits<double>::quiet_NaN();
    double between_dec_arcsec = std::numeric_limits<double>::quiet_NaN();
    // Scatter within the objects against what was claimed: the square
    // root of chi2 per degree of freedom, 1 when the claims are right and
    // above 1 when they are too small. Each object's own mean is taken
    // out first, so a wrong orbit does not enter. Not-a-number with no
    // degrees of freedom.
    double ratio = std::numeric_limits<double>::quiet_NaN();
    int freedom = 0;
    // What added in quadrature to every claimed uncertainty would bring
    // the ratio to 1; 0 when it is already at or under 1.
    double implied_floor_arcsec = 0.0;
    // One clock offset for the night: the value that best explains every
    // object's along mean given its rate. Not-a-number when nothing
    // moves. Its uncertainty is what the objects' own uncertainties give,
    // widened by `clock_disagreement` when that is above 1: the square
    // root of the chi2 per degree of freedom of the objects about the 1
    // offset. Objects that disagree by more than their uncertainties
    // allow are saying that something other than the clock is at work.
    // With 1 moving object the disagreement is not-a-number and nothing
    // is widened.
    double clock_s = std::numeric_limits<double>::quiet_NaN();
    double sigma_clock_s = std::numeric_limits<double>::quiet_NaN();
    double clock_disagreement = std::numeric_limits<double>::quiet_NaN();
};

// `tracks` holds each object's measurements; dropped ones are left out of
// everything.
Night_summary summarize_night(
    const std::vector<std::vector<Known_measurement>> &tracks,
    double prediction_sigma_arcsec);

}  // namespace objectica
