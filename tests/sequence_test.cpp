// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/sequence_test.cpp
// Purpose:       Tests for reading facts from an archive path, naming a
//                frame's rig from the archive first and match rules second,
//                working out the observing night, and grouping frames into
//                sequences. All names and places are invented.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <string>

#include "sequence.hpp"
#include "test_util.hpp"

namespace {

using namespace objectica;

const char *k_obs = R"({
  "archive": {"roots": ["/data/lights/", "/mnt/other"],
              "levels": ["{object}", "{rig}", "{night}", "{filter}"]},
  "sites": [{"name": "Ridge", "latitude_deg": 31.5,
             "longitude_deg": -111.25, "elevation_m": 700.0}],
  "rigs": [
    {"name": "Big", "site": "Ridge",
     "match": {"width": 9576, "height": 6388},
     "time": {"source": "start_plus_half"}},
    {"name": "Small", "site": "Ridge",
     "match": {"width": 6248, "height": 4176},
     "time": {"source": "start_plus_half"}}
  ]
})";

const char *k_table = R"({
  "default_fields": {
    "frame_type": ["IMAGETYP"], "exposure_s": ["EXPTIME"],
    "date_obs": ["DATE-OBS"], "object": ["OBJECT"], "filter": ["FILTER"],
    "gain": ["GAIN"], "offset": ["OFFSET"], "binning": ["XBINNING"],
    "ra": ["RA"], "dec": ["DEC"],
    "site_lat": ["SITELAT"], "site_long": ["SITELONG"]
  },
  "default_frame_types": {"light": "light", "dark": "dark"},
  "dialects": []
})";

// Adds a text card with the key and value given to the header.
void
put(Header &h, const std::string &key, const std::string &value)
{
    Card c;
    c.key = key;
    c.value = value;
    c.is_string = true;
    h.add(c);
}

// The header of a light frame at the invented site with DATE-OBS and EXPTIME
// as given, and GAIN and OBJECT when they are not empty.
Header
light(const std::string &date_obs, const std::string &exposure,
    const std::string &gain, const std::string &object)
{
    Header h;
    put(h, "IMAGETYP", "Light");
    put(h, "DATE-OBS", date_obs);
    put(h, "EXPTIME", exposure);
    if (!gain.empty()) {
        put(h, "GAIN", gain);
    }
    if (!object.empty()) {
        put(h, "OBJECT", object);
    }
    put(h, "SITELAT", "31.5");
    put(h, "SITELONG", "-111.25");
    return h;
}

// True when any of the lines contains `part`.
bool
mentions(const std::vector<std::string> &lines, const std::string &part)
{
    for (const std::string &l : lines) {
        if (l.find(part) != std::string::npos) {
            return true;
        }
    }
    return false;
}

}  // namespace

// Runs the sequence tests: archive paths, rig identity, the observing night,
// field labels, and describing and grouping frames.
int
main()
{
    const Observatory obs = parse_observatory(k_obs);
    const Dialect_table table = parse_dialect_table(k_table);

    // ---- archive paths ----
    Path_facts f = read_archive_path(obs.archive,
        "/data/lights/M57/Big/2026-05-22/CLEAR/frame_0001.fits");
    test::check(f.in_archive && f.object == "M57" && f.rig == "Big" &&
        f.night == "2026-05-22" && f.filter == "CLEAR",
        "all 4 levels captured, with a trailing slash on the root");
    f = read_archive_path(obs.archive,
        "/mnt/other/NGC1/Small/2026-01-01/L/sub/deeper/x.fits");
    test::check(f.in_archive && f.rig == "Small",
        "a second root, and extra folders below the layout");
    test::check(!read_archive_path(obs.archive,
        "/data/lights/M57/Big/x.fits").in_archive,
        "too few folders: not in the layout");
    test::check(!read_archive_path(obs.archive,
        "/data/lightsabers/M57/Big/n/f/x.fits").in_archive,
        "a root must end at a folder boundary");
    test::check(!read_archive_path(obs.archive,
        "/elsewhere/M57/Big/n/f/x.fits").in_archive, "outside every root");
    // A root inside another, listed after it: the longer one is read first,
    // so its own name is not taken for the object and the object for the rig.
    Archive_layout nested = obs.archive;
    nested.roots = {"/data/lights", "/data/lights/MPC"};
    f = read_archive_path(nested,
        "/data/lights/MPC/433/Big/2026-05-22/CLEAR/frame_0001.fits");
    test::check(f.in_archive && f.object == "433" && f.rig == "Big" &&
        f.night == "2026-05-22", "a root inside another is read as itself");
    f = read_archive_path(nested,
        "/data/lights/M57/Big/2026-05-22/CLEAR/frame_0001.fits");
    test::check(f.in_archive && f.object == "M57" && f.rig == "Big",
        "and the outer root still reads its own");
    test::check(!read_archive_path(Archive_layout(),
        "/data/lights/M57/Big/n/f/x.fits").in_archive,
        "no layout configured");
    {
        Archive_layout fixed;
        fixed.roots = {"/a"};
        fixed.levels = {"lights", "{}", "{rig}"};
        test::check(read_archive_path(fixed,
            "/a/lights/whatever/R1/x.fits").rig == "R1",
            "a literal level and a skipped level");
        test::check(!read_archive_path(fixed,
            "/a/darks/whatever/R1/x.fits").in_archive,
            "a literal level must match");
    }
    bool threw = false;
    try {
        parse_observatory(R"({"archive": {"roots": ["/a"]}})");
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "roots without levels is refused");

    // ---- rig identity ----
    Frame_meta meta;
    Path_facts in_big;
    in_big.rig = "Big";
    Rig_identity id = identify_rig(obs, meta, 9576, 6388, in_big);
    test::check(id.name == "Big" && id.source == Rig_source::ArchivePath &&
        id.settings != nullptr && id.warnings.empty(),
        "archive and match rules agree: archive is the source, no warning");
    id = identify_rig(obs, meta, 6248, 4176, in_big);
    test::check(id.name == "Big" && id.settings != nullptr &&
        id.settings->name == "Big" && mentions(id.warnings, "Small"),
        "they disagree: the archive's name stands and the other is named");
    Path_facts in_new;
    in_new.rig = "Brand-New";
    id = identify_rig(obs, meta, 100, 100, in_new);
    test::check(id.name == "Brand-New" && id.settings == nullptr &&
        mentions(id.warnings, "no entry"),
        "an archive rig with no settings here is named and reported");
    id = identify_rig(obs, meta, 6248, 4176, Path_facts());
    test::check(id.name == "Small" && id.source == Rig_source::MatchRules &&
        id.warnings.empty(), "no archive name: match rules decide");
    id = identify_rig(obs, meta, 100, 100, Path_facts());
    test::check(id.name.empty() && id.source == Rig_source::None,
        "neither source: no rig");

    // ---- observing night ----
    const double lon = -111.25;    // local mean time is UTC - 7 h 25 m
    test::check_eq(night_of(*parse_utc("2026-05-23T04:00:00"), lon),
        std::string("2026-05-22"), "evening: 20:35 local on the 22nd");
    test::check_eq(night_of(*parse_utc("2026-05-23T10:00:00"), lon),
        std::string("2026-05-22"), "after midnight: still the 22nd's night");
    test::check_eq(night_of(*parse_utc("2026-05-23T19:24:59"), lon),
        std::string("2026-05-22"), "a second before local noon");
    test::check_eq(night_of(*parse_utc("2026-05-23T19:25:00"), lon),
        std::string("2026-05-23"), "local noon starts the next night");
    test::check_eq(night_of(*parse_utc("2026-01-01T03:00:00"), lon),
        std::string("2025-12-31"), "across a year boundary");
    test::check_eq(night_of(*parse_utc("2026-05-22T13:00:00"), 150.0),
        std::string("2026-05-22"), "an eastern longitude: 23:00 local");

    // ---- field labels ----
    Frame_meta named;
    named.object = "ngc 7000 a";
    Path_facts with_object;
    with_object.object = "NGC7000";
    test::check_eq(field_label(named, with_object), std::string("NGC7000"),
        "the archive's object folder comes first");
    test::check_eq(field_label(named, Path_facts()),
        std::string("NGC7000A"), "header name, spaces out, upper case");
    Frame_meta pointed;
    pointed.ra_deg = 311.42;
    pointed.dec_deg = -2.44;
    test::check_eq(field_label(pointed, Path_facts()),
        std::string("RA311.4-2.4"), "pointing when there is no name");
    test::check_eq(field_label(Frame_meta(), Path_facts()),
        std::string("unknown"), "nothing to go on");

    // ---- describing and grouping ----
    std::vector<Sequence_frame> frames;
    const std::string dir = "/data/lights/M57/Big/2026-05-22/CLEAR/";
    // Deliberately out of time order.
    frames.push_back(describe_frame(dir + "c.fits",
        light("2026-05-23T05:10:00.0", "300", "100", "M 57"), 9576, 6388,
        table, obs));
    frames.push_back(describe_frame(dir + "a.fits",
        light("2026-05-23T05:00:00.0", "300", "100", "M 57"), 9576, 6388,
        table, obs));
    frames.push_back(describe_frame(dir + "b.fits",
        light("2026-05-23T05:05:00.0", "300", "100", "M 57"), 9576, 6388,
        table, obs));
    // Same field and night, another exposure: its own sequence.
    frames.push_back(describe_frame(dir + "short.fits",
        light("2026-05-23T06:00:00.0", "60", "100", "M 57"), 9576, 6388,
        table, obs));
    // Same again, another gain.
    frames.push_back(describe_frame(dir + "gain.fits",
        light("2026-05-23T06:10:00.0", "300", "200", "M 57"), 9576, 6388,
        table, obs));
    // Outside the archive: rig by match rules, night computed, field from
    // the header, no filter.
    frames.push_back(describe_frame("/tmp/loose.fits",
        light("2026-05-23T05:20:00.0", "300", "100", "m 57"), 6248, 4176,
        table, obs));
    // A dark is not part of any sequence.
    {
        Header dark = light("2026-05-23T12:00:00.0", "300", "100", "");
        Card type;
        type.key = "IMAGETYP";
        Header replaced;
        put(replaced, "IMAGETYP", "Dark");
        for (const Card &c : dark.cards()) {
            if (c.key != "IMAGETYP") {
                replaced.add(c);
            }
        }
        frames.push_back(describe_frame("/tmp/dark.fits", replaced, 9576,
            6388, table, obs));
    }
    // A frame with no time at all.
    {
        Header h;
        put(h, "IMAGETYP", "Light");
        put(h, "EXPTIME", "300");
        put(h, "GAIN", "100");
        frames.push_back(describe_frame(dir + "notime.fits", h, 9576, 6388,
            table, obs));
    }

    const Sequence_frame &described = frames[0];
    test::check(described.rig.name == "Big" && described.field == "M57" &&
        described.night == "2026-05-22" && described.filter == "CLEAR" &&
        described.site.site != nullptr,
        "a frame in the archive takes rig, field, night and filter from "
        "its path");
    const Sequence_frame &loose = frames[5];
    test::check(loose.rig.name == "Small" &&
        loose.rig.source == Rig_source::MatchRules &&
        loose.field == "M57" && loose.night == "2026-05-22" &&
        loose.filter == "-",
        "a frame outside it falls back to rules, header and computed night");

    int skipped = 0;
    const std::vector<Sequence> seqs =
        build_sequences(std::move(frames), skipped);
    test::check_eq(skipped, 1, "the dark is left out");
    test::check_eq(seqs.size(), std::size_t(4),
        "4 sequences: the main one, the short exposure, the other gain, "
        "and the loose frame");
    const Sequence *main_seq = nullptr;
    for (const Sequence &s : seqs) {
        if (s.key.rig == "Big" && s.key.exposure_s == 300.0 &&
            s.key.gain == 100.0) {
            main_seq = &s;
        }
    }
    test::check(main_seq != nullptr, "the main sequence exists");
    if (main_seq != nullptr) {
        test::check_eq(main_seq->frames.size(), std::size_t(4),
            "3 timed frames and the one without a time");
        test::check(main_seq->frames[0].path == dir + "a.fits" &&
            main_seq->frames[1].path == dir + "b.fits" &&
            main_seq->frames[2].path == dir + "c.fits",
            "frames are ordered by time, not by the order given");
        test::check(main_seq->frames[3].path == dir + "notime.fits",
            "a frame without a time goes last");
        test::check_eq(main_seq->without_time, 1, "counted as without time");
        test::check_eq(main_seq->timing_suspect, 0,
            "the timed frames are not suspect");
    }
    // Ordering of the list itself: Big before Small.
    test::check(seqs.front().key.rig == "Big" &&
        seqs.back().key.rig == "Small", "sequences are ordered by rig");

    int none = 0;
    test::check(build_sequences({}, none).empty() && none == 0,
        "no frames, no sequences");
    return test::test_result();
}
