// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/selection_test.cpp
// Purpose:       Tests for the calibration store: saving and loading,
//                suggestions and the rules that admit, exclude and rank
//                masters, and resolving a sequence's calibration from a
//                selection, a rig default, or neither.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>

#include "fits_fixture.hpp"
#include "selection.hpp"
#include "test_util.hpp"

namespace {

using namespace objectica;
using Status = Resolved_calibration::Status;

// A master record of the kind given, 9576 by 6388 pixels, unbinned, that
// states nothing else.
Master_record
master(const std::string &path, Frame_type kind)
{
    Master_record m;
    m.path = path;
    m.kind = kind;
    m.width = 9576;
    m.height = 6388;
    m.binning = 1.0;
    return m;
}

// A master dark at gain 100 and offset 50, with the exposure in seconds, the
// temperature in degrees C and the UTC time it was taken.
Master_record
dark(const std::string &path, double exposure, double temp,
    const std::string &taken)
{
    Master_record m = master(path, Frame_type::MasterDark);
    m.gain = 100.0;
    m.offset = 50.0;
    m.exposure_s = exposure;
    m.temp_c = temp;
    m.taken = parse_utc(taken);
    return m;
}

// A master flat of the filter given, taken at the UTC time given.
Master_record
flat(const std::string &path, const std::string &filter,
    const std::string &taken)
{
    Master_record m = master(path, Frame_type::MasterFlat);
    m.filter = filter;
    m.taken = parse_utc(taken);
    return m;
}

// A sequence of 300 s frames at gain 100, offset 50, on 2026-05-22.
Sequence
sequence()
{
    Sequence s;
    s.key.rig = "Big";
    s.key.night = "2026-05-22";
    s.key.field = "M57";
    s.key.filter = "CLEAR";
    s.key.width = 9576;
    s.key.height = 6388;
    s.key.exposure_s = 300.0;
    s.key.gain = 100.0;
    s.key.offset = 50.0;
    s.key.binning = 1.0;
    Sequence_frame f;
    f.meta.ccd_temp_c = 0.0;
    f.timing.mid_exposure = parse_utc("2026-05-23T05:00:00");
    s.frames.push_back(f);
    return s;
}

// The path of the first suggestion, or "(none)" when the list is empty.
std::string
first_path(const std::vector<Suggestion> &list)
{
    return list.empty() ? "(none)" : list.front().master->path;
}

// True when any of the suggestion's reasons contains `part`.
bool
reason_has(const Suggestion &s, const std::string &part)
{
    for (const std::string &r : s.reasons) {
        if (r.find(part) != std::string::npos) {
            return true;
        }
    }
    return false;
}

// True when any of the resolved calibration's notes contains `part`.
bool
note_has(const Resolved_calibration &r, const std::string &part)
{
    for (const std::string &n : r.notes) {
        if (n.find(part) != std::string::npos) {
            return true;
        }
    }
    return false;
}

}  // namespace

// Runs the calibration store tests: suggestions of darks, flats and bias,
// unstated facts, resolving from a selection or a rig default, saving and
// loading, and stores that must be refused.
int
main()
{
    const Sequence seq = sequence();

    // ---- suggestions: darks ----
    {
        Calibration_store store;
        store.add_master(dark("/m/d300_old.fits", 300, 0.0,
            "2025-12-19T04:00:00"));
        store.add_master(dark("/m/d300_new.fits", 300, 0.0,
            "2026-05-20T04:00:00"));
        store.add_master(dark("/m/d300_warm.fits", 300, 3.0,
            "2026-05-22T04:00:00"));
        store.add_master(dark("/m/d120.fits", 120, 0.0,
            "2026-05-22T04:00:00"));
        Master_record other_gain = dark("/m/d300_g200.fits", 300, 0.0,
            "2026-05-22T04:00:00");
        other_gain.gain = 200.0;
        store.add_master(other_gain);
        Master_record small = dark("/m/d300_small.fits", 300, 0.0,
            "2026-05-22T04:00:00");
        small.width = 6248;
        store.add_master(small);
        Master_record binned = dark("/m/d300_bin2.fits", 300, 0.0,
            "2026-05-22T04:00:00");
        binned.binning = 2.0;
        store.add_master(binned);
        store.add_master(flat("/m/f.fits", "CLEAR", "2026-05-22T12:00:00"));

        const std::vector<Suggestion> s =
            suggest(Frame_type::MasterDark, seq, store);
        test::check_eq(s.size(), std::size_t(3), "3 darks fit; another "
            "exposure, gain, size, binning and a flat are left out");
        test::check_eq(first_path(s), std::string("/m/d300_new.fits"),
            "the same-temperature dark nearest in date ranks first");
        test::check(s.size() == 3 && s[1].master->path == "/m/d300_old.fits"
            && s[2].master->path == "/m/d300_warm.fits",
            "then the older one; the dark 3 degrees warmer ranks last "
            "though it is the most recent");
        test::check(!s.empty() && reason_has(s[0], "exposure 300 matches") &&
            reason_has(s[0], "gain 100 matches") &&
            reason_has(s[0], "days before"), "reasons are stated");
    }

    // ---- an unstated fact does not exclude, but is flagged and ranks lower
    {
        Calibration_store store;
        Master_record vague = master("/m/vague.xisf", Frame_type::MasterDark);
        vague.exposure_s = 300.0;
        vague.taken = parse_utc("2026-05-22T04:00:00");
        store.add_master(vague);    // states no gain, offset, temperature
        store.add_master(dark("/m/stated.fits", 300, 0.0,
            "2025-06-01T04:00:00"));
        const std::vector<Suggestion> s =
            suggest(Frame_type::MasterDark, seq, store);
        test::check_eq(s.size(), std::size_t(2),
            "a master that does not state its gain still fits");
        test::check_eq(first_path(s), std::string("/m/stated.fits"),
            "but one that states and matches everything ranks above it, "
            "even a year older");
        test::check(s.size() == 2 && reason_has(s[1], "unverified"),
            "and the unstated facts are named as unverified");

        Master_record no_exposure =
            master("/m/noexp.fits", Frame_type::MasterDark);
        Calibration_store only;
        only.add_master(no_exposure);
        test::check(suggest(Frame_type::MasterDark, seq, only).size() == 1,
            "a dark that states no exposure is offered, unverified");
    }

    // ---- suggestions: flats and bias ----
    {
        Calibration_store store;
        store.add_master(flat("/m/f_far.fits", "CLEAR",
            "2025-12-01T12:00:00"));
        store.add_master(flat("/m/f_after.fits", "CLEAR",
            "2026-05-25T12:00:00"));
        store.add_master(flat("/m/f_ha.fits", "Ha", "2026-05-22T12:00:00"));
        const std::vector<Suggestion> s =
            suggest(Frame_type::MasterFlat, seq, store);
        test::check_eq(s.size(), std::size_t(2),
            "a flat of another filter is left out");
        test::check_eq(first_path(s), std::string("/m/f_after.fits"),
            "the flat nearest in date ranks first, even if taken after");
        test::check(!s.empty() && reason_has(s[0], "days after"),
            "and says it was taken after");

        Sequence no_filter = seq;
        no_filter.key.filter = "-";
        test::check_eq(suggest(Frame_type::MasterFlat, no_filter, store)
            .size(), std::size_t(3),
            "a sequence that names no filter cannot exclude by filter");

        Master_record b = master("/m/bias.fits", Frame_type::MasterBias);
        b.gain = 100.0;
        b.offset = 50.0;
        store.add_master(b);
        Master_record b9 = master("/m/bias_o9.fits", Frame_type::MasterBias);
        b9.gain = 100.0;
        b9.offset = 9.0;
        store.add_master(b9);
        test::check_eq(first_path(suggest(Frame_type::MasterBias, seq,
            store)), std::string("/m/bias.fits"), "bias by gain and offset");
        test::check_eq(suggest(Frame_type::MasterBias, seq, store).size(),
            std::size_t(1), "a bias at another offset is left out");
        test::check(suggest(Frame_type::MasterDark, seq, store).empty(),
            "no darks registered: no dark suggestion");
    }

    // ---- resolving ----
    {
        Calibration_store store;
        store.add_master(dark("/m/d300.fits", 300, 0.0,
            "2026-05-20T04:00:00"));
        store.add_master(flat("/m/f.fits", "CLEAR", "2026-05-22T12:00:00"));

        Resolved_calibration r = resolve_calibration(seq, store);
        test::check(r.status == Status::Held && r.dark.empty() &&
            r.flat.empty(), "nothing chosen: held, though masters that fit "
            "are registered");

        store.rig_defaults["Other"].dark = "match";
        test::check(resolve_calibration(seq, store).status == Status::Held,
            "another rig's default does not apply");

        store.rig_defaults["Big"].process_uncalibrated = true;
        r = resolve_calibration(seq, store);
        test::check(r.status == Status::Uncalibrated && r.dark.empty(),
            "a rig set to go on uncalibrated does so, and applies nothing");

        store.rig_defaults["Big"].dark = "match";
        store.rig_defaults["Big"].flat = "match";
        store.rig_defaults["Big"].bias = "none";
        r = resolve_calibration(seq, store);
        test::check(r.status == Status::RigDefault &&
            r.dark == "/m/d300.fits" && r.flat == "/m/f.fits" &&
            r.bias.empty() && r.chosen_by == "rig default",
            "defaults set to match take the best fitting masters");
        test::check(note_has(r, "best match") && note_has(r, "use none"),
            "and the notes say how each was arrived at");

        store.rig_defaults["Big"].flat = "/m/pinned_flat.fits";
        r = resolve_calibration(seq, store);
        test::check(r.flat == "/m/pinned_flat.fits",
            "a default may name one master outright");

        // A 60 s sequence on the same rig: no dark fits.
        Sequence short_seq = seq;
        short_seq.key.exposure_s = 60.0;
        store.rig_defaults["Big"].flat = "match";
        r = resolve_calibration(short_seq, store);
        test::check(r.status == Status::RigDefault && r.dark.empty() &&
            r.flat == "/m/f.fits" && note_has(r, "no registered master"),
            "when no dark fits, none is applied and the note says so; the "
            "flat still is");
        store.rig_defaults["Big"].flat = "";
        store.rig_defaults["Big"].process_uncalibrated = false;
        test::check(resolve_calibration(short_seq, store).status ==
            Status::Held, "defaults that yield no master at all: held");

        // The observer's own selection outranks every default.
        Selection sel;
        sel.key = seq.key;
        sel.dark = "/m/chosen_dark.fits";
        sel.chosen_by = "observer";
        sel.chosen_at = "2026-12-10T19:00:00";
        sel.note = "testing";
        store.set_selection(sel);
        r = resolve_calibration(seq, store);
        test::check(r.status == Status::Selected &&
            r.dark == "/m/chosen_dark.fits" && r.flat.empty() &&
            r.chosen_by == "observer" && note_has(r, "testing"),
            "a selection is used as given: its dark, and no flat because "
            "none was chosen");
        test::check(resolve_calibration(short_seq, store).status ==
            Status::Held, "a selection applies to its own sequence only");

        sel.dark = "/m/second_thoughts.fits";
        store.set_selection(sel);
        test::check(store.selections.size() == 1 &&
            resolve_calibration(seq, store).dark ==
            "/m/second_thoughts.fits", "choosing again replaces the choice");

        // ---- saving and loading keeps everything ----
        const std::string path =
            test::temp_path("store_dir") + "/sub/calibration.json";
        save_calibration_store(path, store);
        const Calibration_store back = load_calibration_store(path);
        test::check_eq(back.masters.size(), store.masters.size(),
            "masters survive a save and load");
        const Master_record *d = back.find_master("/m/d300.fits");
        test::check(d != nullptr && d->kind == Frame_type::MasterDark &&
            d->exposure_s && *d->exposure_s == 300.0 && d->taken &&
            *d->taken == *parse_utc("2026-05-20T04:00:00") && !d->filter,
            "with their facts, and unstated facts still unstated");
        test::check(back.rig_defaults.count("Big") == 1 &&
            back.rig_defaults.at("Big").dark == "match" &&
            back.rig_defaults.at("Big").bias == "none" &&
            !back.rig_defaults.at("Big").process_uncalibrated &&
            back.rig_defaults.at("Other").dark == "match",
            "rig defaults survive");
        const Resolved_calibration again = resolve_calibration(seq, back);
        test::check(again.status == Status::Selected &&
            again.dark == "/m/second_thoughts.fits" &&
            note_has(again, "testing"), "the selection survives and still "
            "resolves");
        test::check_eq(format_calibration_store(back),
            format_calibration_store(store),
            "saving what was loaded gives the same text");

        Calibration_store edit = back;
        test::check(edit.remove_master("/m/d300.fits") &&
            !edit.remove_master("/m/d300.fits") &&
            edit.find_master("/m/d300.fits") == nullptr,
            "a master can be removed, once");
        std::filesystem::remove_all(test::temp_path("store_dir"));
    }

    // ---- files ----
    test::check(load_calibration_store("/no/such/calibration.json")
        .masters.empty(), "a store that does not exist yet is empty");
    for (const char *bad : {"not json",
        R"({"masters": [{"path": "/a", "kind": "light",
            "width": 1, "height": 1}]})",
        R"({"masters": [{"path": "/a"}]})",
        R"({"rig_defaults": {"R": {"unselected": "guess"}}})",
        R"({"selections": [{"dark": "/a"}]})"}) {
        bool threw = false;
        try {
            parse_calibration_store(bad);
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, std::string("refuses store: ") + bad);
    }
    test::check(parse_calibration_store("{}").selections.empty(),
        "an empty store is valid");
    return test::test_result();
}
