// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/plan/nina_sequence.hpp
// Purpose:       A night's sequence for N.I.N.A., made from a template
//                sequence the site saved in N.I.N.A.: 1 copy of the
//                template's target block for each target, each with its
//                own name, place, time window and exposure, checked
//                before it is written.
// Created:       2026-12-18
// Last Modified: 2026-12-18
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The design is docs/design-nina-sequences.md. What the format holds was
// read from N.I.N.A.'s source (release/3.2.x, saved under
// evidence/m5/nina/source/) and from sequences N.I.N.A. 3.2.0 wrote:
//
//   - Newtonsoft.Json with TypeNameHandling.All and
//     PreserveReferencesHandling.All: every object has "$type" and "$id",
//     a second mention of an object is {"$ref": "<id>"}, and a collection
//     is an object holding "$values". N.I.N.A. resolves a "$ref" against
//     the objects already read, so every one must follow its "$id".
//   - An entry N.I.N.A. cannot read becomes an "Unknown" placeholder and
//     the load goes on, so the file is checked here before it is written.
//   - A target's coordinates are J2000, as whole hours, minutes and
//     seconds of RA and a sign, degrees, minutes and seconds of Dec.
//   - "Wait for time" and "Loop until time" hold a local clock time with
//     no date and no time zone, compared with the observatory computer's
//     own clock; a time before sunrise counts as the next morning.
//
// Each object's fields keep the template's order: the smaller objects are
// read by Newtonsoft's default reader, which expects "$id" and "$type"
// first (derived from its documentation, not tested here).
//
// The template's parts are found by what they hold: the target area holds
// exactly 1 target block (a DeepSkyObjectContainer); of the block's parts,
// the one with a "Loop until time" (TimeCondition) is the imaging part,
// the ones before it are preparation and must hold exactly 1 "Wait for
// time" (WaitForTime), and the ones after it are closure. Closure goes
// only in the last block (David's decision, 2026-12-18).
#pragma once

#include <stdexcept>
#include <string>
#include <vector>

namespace objectica {

// A template or a sequence N.I.N.A. could not run as intended.
struct Nina_error : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// A time of day on the observatory computer's clock.
struct Clock_time {
    int hours = 0;          // 0 to 23
    int minutes = 0;        // 0 to 59
    int seconds = 0;        // 0 to 59
};

// What 1 target block of a night's sequence is to hold.
struct Sequence_block {
    std::string name;       // the object, as the MPC writes it
    double ra_deg = 0.0;    // J2000 (ICRF), 0 to under 360
    double dec_deg = 0.0;   // -90 to 90
    Clock_time start;       // its "Wait for time"
    Clock_time end;         // its "Loop until time"
    double exposure_s = 0.0;    // each frame; at most the template's
    int count = 0;              // frames asked for; the end time stops it
};

// A block as read back from a sequence.
struct Read_block {
    Sequence_block block;
    bool closure = false;   // it holds the template's closure part
};

// What a template is, once it has been checked.
struct Nina_template {
    std::string text;           // the file as read
    std::string target_name;    // the target the template was made from
    double exposure_s = 0.0;    // the longest exposure in its imaging part
    int preparation_parts = 0;
    int closure_parts = 0;
};

// Reads and checks a template sequence (the file's text, with or without
// a byte order mark). Throws Nina_error naming what is wrong: not JSON,
// not a sequence, a target area without exactly 1 target block, a
// missing or extra "Wait for time" or "Loop until time", a reference from
// the block to anything outside it but its parent, or into the closure
// part from before it.
Nina_template read_nina_template(const std::string &text);

// Converts a place to N.I.N.A.'s fields, rounded to 0.001 second of RA
// and 0.01 arcsecond of Dec with the carries made. Throws Nina_error for
// a place outside 0 to 360 or -90 to 90 degrees. The degrees of a southern
// place carry the sign, as N.I.N.A. writes them (0 stays 0, and the flag
// alone says south); minutes and seconds never do.
struct Nina_coordinates {
    int ra_hours = 0;
    int ra_minutes = 0;
    double ra_seconds = 0.0;
    bool negative_dec = false;
    int dec_degrees = 0;
    int dec_minutes = 0;
    double dec_seconds = 0.0;
};
Nina_coordinates nina_coordinates(double ra_deg, double dec_deg);

// The night's sequence: the template with its target block copied once for
// each of `blocks`, in that order, the closure part kept in the last only,
// and the whole named `root_name`. Each exposure is rounded down to a
// whole second and never longer than the template's. Ids are renumbered
// in the order of the file. The result is checked by
// check_nina_sequence; a sequence that fails is not returned and
// Nina_error says why. Lines end in CR LF, as N.I.N.A.'s own files do.
std::string write_nina_sequence(const Nina_template &tmpl,
    const std::string &root_name, const std::vector<Sequence_block> &blocks);

// The target blocks of a sequence, in order. Throws Nina_error for a file
// that is not a sequence of the template's shape.
std::vector<Read_block> read_nina_sequence(const std::string &text);

// What is wrong with a sequence written from `tmpl` for `blocks`, 1
// sentence each; empty when nothing is. Checked: every "$id" unique and
// every "$ref" after the "$id" it names; outside the target area, the
// file as the template has it but for the root's name; each block, field
// by field and in the same order, as the template's but for the fields
// the design lets change, and those holding what was asked for; the
// closure part in the last block only.
std::vector<std::string> check_nina_sequence(const Nina_template &tmpl,
    const std::string &text, const std::vector<Sequence_block> &blocks);

}  // namespace objectica
