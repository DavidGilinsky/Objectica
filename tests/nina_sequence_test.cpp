// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/nina_sequence_test.cpp
// Purpose:       Tests of the N.I.N.A. sequence writer: reading and
//                refusing templates, places in N.I.N.A.'s fields, a night
//                of 3 blocks written and read back, and the checks that
//                stop a faulty file.
// Created:       2026-12-18
// Last Modified: 2026-12-18
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The template is invented (tests/nina_fixture.hpp). The site's own is
// read only when OBJ_TEST_NINA_TEMPLATE names it.

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "json.hpp"
#include "nina_fixture.hpp"
#include "nina_sequence.hpp"
#include "test_util.hpp"

namespace {

using objectica::Clock_time;
using objectica::Nina_error;
using objectica::Nina_template;
using objectica::Sequence_block;
using Json = nlohmann::ordered_json;

// The template, changed by `change`, as text.
std::string
changed_template(const std::function<void(Json &)> &change)
{
    Json j = Json::parse(nina_fixture::template_text());
    change(j);
    return j.dump(2);
}

// The target block of a parsed template or sequence, by its place.
Json &
block_at(Json &root, std::size_t i)
{
    return root["Items"]["$values"][1]["Items"]["$values"][i];
}

// True when reading `text` as a template throws Nina_error with `words` in
// its message.
bool
refused(const std::string &text, const std::string &words)
{
    try {
        objectica::read_nina_template(text);
    } catch (const Nina_error &e) {
        const bool ok = std::string(e.what()).find(words) !=
            std::string::npos;
        if (!ok) {
            std::cerr << "  refused for another reason: " << e.what()
                      << "\n";
        }
        return ok;
    }
    return false;
}

// The number of time source objects (with an "$id") in a sequence.
std::size_t
time_sources(const Json &j)
{
    std::size_t n = 0;
    std::function<void(const Json &)> walk = [&](const Json &o) {
        if (o.is_object()) {
            n += o.contains("$id") && o.value("$type", "").rfind(
                "NINA.Sequencer.Utility.DateTimeProvider.", 0) == 0 ? 1 : 0;
            for (const auto &item : o.items()) {
                walk(item.value());
            }
        } else if (o.is_array()) {
            for (const auto &item : o) {
                walk(item);
            }
        }
    };
    walk(j);
    return n;
}

// A clock time.
Clock_time
clock(int h, int m, int s)
{
    Clock_time t;
    t.hours = h;
    t.minutes = m;
    t.seconds = s;
    return t;
}

// 3 invented targets, the last crossing midnight.
std::vector<Sequence_block>
three_blocks()
{
    std::vector<Sequence_block> b(3);
    b[0].name = "(1036) Ganymed";
    b[0].ra_deg = 41.25;
    b[0].dec_deg = 12.5;
    b[0].start = clock(21, 10, 0);
    b[0].end = clock(21, 45, 30);
    b[0].exposure_s = 123.7;
    b[0].count = 17;
    b[1].name = "(433) Eros";
    b[1].ra_deg = 300.0;
    b[1].dec_deg = -33.75;
    b[1].start = clock(22, 0, 0);
    b[1].end = clock(23, 50, 0);
    b[1].exposure_s = 500.0;        // longer than the template's
    b[1].count = 22;
    b[2].name = "(1862) Apollo";
    b[2].ra_deg = 0.5;
    b[2].dec_deg = -0.25;
    b[2].start = clock(23, 55, 0);
    b[2].end = clock(0, 40, 0);
    b[2].exposure_s = 60.0;
    b[2].count = 45;
    return b;
}

// Reading the invented template.
void
test_template_reads()
{
    const Nina_template t =
        objectica::read_nina_template(nina_fixture::template_text());
    test::check_eq(t.target_name, std::string("M 42"), "template's target");
    test::check_eq(t.exposure_s, 300.0, "template's exposure");
    test::check_eq(t.preparation_parts, 1, "preparation parts");
    test::check_eq(t.closure_parts, 1, "closure parts");
    // A byte order mark is allowed.
    const Nina_template b = objectica::read_nina_template(
        "\xEF\xBB\xBF" + nina_fixture::template_text());
    test::check_eq(b.target_name, std::string("M 42"), "with a BOM");
}

// Templates of the wrong shape are refused, each for its own reason.
void
test_template_refusals()
{
    test::check(refused("{", "not JSON"), "not JSON");
    test::check(refused(changed_template([](Json &j) {
        j["$type"] = "NINA.Sequencer.Container.SequentialContainer, "
            "NINA.Sequencer";
    }), "not a N.I.N.A. sequence"), "root of the wrong class");
    test::check(refused(changed_template([](Json &j) {
        j["Items"]["$values"].erase(1);
    }), "0 target areas"), "no target area");
    test::check(refused(changed_template([](Json &j) {
        Json extra = j["Items"]["$values"][0]["Items"]["$values"][0];
        extra["$id"] = "900";
        extra["Parent"]["$ref"] = "9";
        j["Items"]["$values"][1]["Items"]["$values"].push_back(extra);
    }), "1 target block and nothing else"), "something beside the block");
    test::check(refused(changed_template([](Json &j) {
        j["Items"]["$values"][1]["Items"]["$values"] = Json::array();
    }), "1 target block"), "no block");
    test::check(refused(changed_template([](Json &j) {
        block_at(j, 0)["Items"]["$values"][1]["Conditions"]["$values"]
            [1]["$type"] = "NINA.Sequencer.Conditions.MoonAltitudeCondition, "
            "NINA.Sequencer";
    }), "\"Loop until time\""), "no Loop until time");
    test::check(refused(changed_template([](Json &j) {
        block_at(j, 0)["Items"]["$values"][0]["Items"]["$values"]
            [1]["$type"] = "NINA.Sequencer.SequenceItem.Utility."
            "WaitForSunAltitude, NINA.Sequencer";
    }), "\"Wait for time\""), "no Wait for time");
    test::check(refused(changed_template([](Json &j) {
        // A second "Wait for time", in the imaging part.
        Json wait = block_at(j, 0)["Items"]["$values"][0]["Items"]["$values"]
            [1];
        wait["$id"] = "901";
        wait["SelectedProvider"] = {{"$ref", "26"}};
        wait["Parent"]["$ref"] = "31";
        block_at(j, 0)["Items"]["$values"][1]["Items"]["$values"].push_back(
            wait);
    }), "\"Wait for time\""), "a second Wait for time");
    test::check(refused(changed_template([](Json &j) {
        block_at(j, 0)["Items"]["$values"][0]["Items"]["$values"]
            [0]["Parent"]["$ref"] = "4";
    }), "outside it"), "a reference out of the block");
    test::check(refused(changed_template([](Json &j) {
        j["Triggers"]["$values"][0]["Parent"]["$ref"] = "19";
    }), "refers into it"), "a reference into the block");
    test::check(refused(changed_template([](Json &j) {
        j["Items"]["$values"][2]["Parent"]["$ref"] = "999";
    }), "references are broken"), "a reference to nothing");
    test::check(refused(changed_template([](Json &j) {
        block_at(j, 0)["Items"]["$values"][1]["Conditions"]["$values"]
            [1].erase("Seconds");
    }), "Seconds"), "a time instruction without its seconds");
    test::check(refused(changed_template([](Json &j) {
        block_at(j, 0)["Items"]["$values"][1]["Items"]["$values"] =
            Json::array();
    }), "no exposure"), "no exposure");
}

// The declination N.I.N.A. arrives at when it reads the 4 fields in the
// file's order, in degrees: its property setters and its step after
// reading, copied from NINA.Astrometry/InputCoordinates.cs (release
// 3.2.x). Each setter reads the minutes or seconds held so far.
double
nina_reads_dec(const objectica::Nina_coordinates &c)
{
    double dec = 0.0;
    const auto minutes_held = [&]() {
        return std::floor(std::fmod(std::fabs(dec * 60.0), 60.0));
    };
    const auto seconds_held = [&]() {
        return std::fmod(std::fabs(dec * 3600.0), 60.0);
    };
    const bool south = c.negative_dec;
    // DecDegrees
    dec = south ? c.dec_degrees - minutes_held() / 60.0 -
        seconds_held() / 3600.0 : c.dec_degrees + minutes_held() / 60.0 +
        seconds_held() / 3600.0;
    // DecMinutes
    dec = south ? dec + minutes_held() / 60.0 - c.dec_minutes / 60.0 :
        dec - minutes_held() / 60.0 + c.dec_minutes / 60.0;
    // DecSeconds
    dec = south ? dec + seconds_held() / 3600.0 - c.dec_seconds / 3600.0 :
        dec - seconds_held() / 3600.0 + c.dec_seconds / 3600.0;
    // OnDeserialized
    if (south && dec > 0.0) {
        dec = -dec;
    }
    return dec;
}

// What N.I.N.A. makes of the fields is the place asked for, south of the
// equator too. The first night's file had southern degrees without their
// sign, and N.I.N.A. pointed 1.2 degrees north of (66251).
void
test_nina_reads_the_place()
{
    for (const double dec : {-4.606928, -0.5, -0.004, -23.429333, -89.75,
        -12.601414, 0.0, 0.25, 39.464369, 89.5}) {
        const auto c = objectica::nina_coordinates(100.0, dec);
        test::check(std::fabs(nina_reads_dec(c) - dec) < 0.01 / 3600.0 + 1e-9,
            "N.I.N.A. reads Dec " + std::to_string(dec) + " as written");
        test::check(c.dec_minutes >= 0 && c.dec_seconds >= 0.0,
            "minutes and seconds carry no sign");
    }
    const auto c = objectica::nina_coordinates(62.489, -4.606928);
    test::check(c.negative_dec && c.dec_degrees == -4 && c.dec_minutes == 36,
        "(66251)'s degrees carry the sign");
    const auto z = objectica::nina_coordinates(10.0, -0.5);
    test::check(z.negative_dec && z.dec_degrees == 0 && z.dec_minutes == 30,
        "south of the equator by under a degree: the flag alone");
}

// Places in N.I.N.A.'s fields, with the carries.
void
test_coordinates()
{
    using objectica::nina_coordinates;
    const auto a = nina_coordinates(83.82208333, -5.39111111);
    test::check(a.ra_hours == 5 && a.ra_minutes == 35 &&
        std::fabs(a.ra_seconds - 17.3) < 1e-9, "M 42's RA");
    test::check(a.negative_dec && a.dec_degrees == -5 &&
        a.dec_minutes == 23 && std::fabs(a.dec_seconds - 28.0) < 1e-9,
        "M 42's Dec");
    const auto b = nina_coordinates(359.99999999, 89.999999999);
    test::check(b.ra_hours == 0 && b.ra_minutes == 0 && b.ra_seconds == 0.0,
        "RA rounding up to 24h wraps to 0");
    test::check(!b.negative_dec && b.dec_degrees == 90 &&
        b.dec_minutes == 0 && b.dec_seconds == 0.0, "Dec carries to 90");
    const auto c = nina_coordinates(15.0 * (1.0 + 59.0 / 60.0 +
        59.9996 / 3600.0), -0.0000001);
    test::check(c.ra_hours == 2 && c.ra_minutes == 0 && c.ra_seconds == 0.0,
        "seconds rounding to 60 carry into minutes and hours");
    test::check(!c.negative_dec && c.dec_degrees == 0 &&
        c.dec_seconds == 0.0, "a Dec that rounds to 0 is not negative");
    for (const auto &bad : {std::make_pair(360.0, 0.0),
        std::make_pair(-0.1, 0.0), std::make_pair(10.0, 90.5),
        std::make_pair(std::nan(""), 0.0)}) {
        bool threw = false;
        try {
            nina_coordinates(bad.first, bad.second);
        } catch (const Nina_error &) {
            threw = true;
        }
        test::check(threw, "a place out of range is refused");
    }
}

// A night of 3 blocks, written and read back.
void
test_write_three()
{
    const Nina_template t =
        objectica::read_nina_template(nina_fixture::template_text());
    const std::vector<Sequence_block> asked = three_blocks();
    const std::string text = objectica::write_nina_sequence(t,
        "objectica-2026-12-20-application", asked);
    test::check(text.find("\r\n") != std::string::npos, "CR LF lines");
    bool lone = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        lone = lone || (text[i] == '\n' && (i == 0 || text[i - 1] != '\r'));
    }
    test::check(!lone, "no line ends in LF alone");
    const auto back = objectica::read_nina_sequence(text);
    test::check_eq(back.size(), std::size_t(3), "3 blocks read back");
    const double exposures[] = {123.0, 300.0, 60.0};
    for (std::size_t i = 0; i < back.size() && i < 3; ++i) {
        const Sequence_block &b = back[i].block;
        const std::string what = "block " + std::to_string(i + 1);
        test::check_eq(b.name, asked[i].name, what + " name");
        test::check(std::fabs(b.ra_deg - asked[i].ra_deg) < 1e-5 &&
            std::fabs(b.dec_deg - asked[i].dec_deg) < 1e-5, what +
            " place");
        test::check(b.start.hours == asked[i].start.hours &&
            b.start.minutes == asked[i].start.minutes &&
            b.start.seconds == asked[i].start.seconds, what + " start");
        test::check(b.end.hours == asked[i].end.hours &&
            b.end.minutes == asked[i].end.minutes &&
            b.end.seconds == asked[i].end.seconds, what + " end");
        test::check_eq(b.exposure_s, exposures[i], what + " exposure");
        test::check_eq(b.count, asked[i].count, what + " count");
        test::check_eq(back[i].closure, i == 2, what + " closure");
    }
    test::check(objectica::check_nina_sequence(t, text, asked).empty(),
        "the written sequence passes its own checks");
    Json j = Json::parse(text);
    test::check_eq(j["Name"].get<std::string>(),
        std::string("objectica-2026-12-20-application"), "root name");
    // Ids are 1, 2, 3, ... in the order of the file.
    long expect = 1;
    bool ordered = true;
    std::function<void(const Json &)> walk = [&](const Json &o) {
        if (o.is_object()) {
            if (o.contains("$id")) {
                ordered = ordered &&
                    o["$id"].get<std::string>() == std::to_string(expect);
                ++expect;
            }
            for (const auto &item : o.items()) {
                walk(item.value());
            }
        } else if (o.is_array()) {
            for (const auto &item : o) {
                walk(item);
            }
        }
    };
    walk(j);
    test::check(ordered, "ids numbered in the order of the file");
    // N.I.N.A. holds 1 time source of each kind and hands it to every step
    // that reads one, so the file holds it once, in the first block, and
    // every later step refers to it.
    test::check_eq(time_sources(j), std::size_t(1), "1 time source object");
    const std::string provider = block_at(j, 0)["Items"]["$values"][0]
        ["Items"]["$values"][1]["SelectedProvider"].value("$id", "");
    test::check(!provider.empty(), "the first block holds the time source");
    for (std::size_t i = 0; i < 3; ++i) {
        Json &b = block_at(j, i);
        const std::string what = "block " + std::to_string(i + 1);
        const Json &wait = b["Items"]["$values"][0]["Items"]["$values"][1]
            ["SelectedProvider"];
        test::check(i == 0 || (wait.size() == 1 &&
            wait.value("$ref", "") == provider), what + ": its Wait for "
            "time refers to the file's time source");
        const std::string ref = b["Items"]["$values"][1]["Conditions"]
            ["$values"][1]["SelectedProvider"].value("$ref", "");
        test::check_eq(ref, provider, what + ": its Loop until time "
            "refers to the file's time source");
        test::check(b["ExposureInfoList"]["$values"].empty(), what +
            ": the template's tally emptied");
        test::check_eq(b["Parent"]["$ref"].get<std::string>(),
            j["Items"]["$values"][1]["$id"].get<std::string>(), what +
            ": parent is the target area");
        // The inherited copy of the place moved with it; the Sun's zero
        // place did not.
        const Json &center = b["Items"]["$values"][0]["Items"]["$values"][3]
            ["Coordinates"];
        test::check_eq(center["RAHours"], b["Target"]["InputCoordinates"]
            ["RAHours"], what + ": Center's copy of the place");
        const Json &sun = b["Items"]["$values"][1]["Conditions"]["$values"]
            [0]["Data"]["Coordinates"];
        test::check(sun["RAHours"] == 0 && sun["DecDegrees"] == 0, what +
            ": the Sun's place untouched");
        test::check(b["Items"]["$values"][1]["Items"]["$values"][0]["Gain"]
            == 100, what + ": gain kept");
    }
    // Outside the blocks the file is the template's.
    Json want = Json::parse(nina_fixture::template_text());
    test::check_eq(j["Items"]["$values"][0]["Items"]["$values"][0]["$type"],
        want["Items"]["$values"][0]["Items"]["$values"][0]["$type"],
        "start area kept");
    test::check_eq(j["Triggers"]["$values"].size(), std::size_t(1),
        "trigger over the whole kept");
    // A template whose time instructions carry an offset: the copies hold
    // the times asked for, with no offset.
    const Nina_template offset = objectica::read_nina_template(
        changed_template([](Json &j) {
            block_at(j, 0)["Items"]["$values"][0]["Items"]["$values"][1]
                ["MinutesOffset"] = 15;
            block_at(j, 0)["Items"]["$values"][1]["Conditions"]["$values"]
                [1]["MinutesOffset"] = -20;
        }));
    const std::string shifted = objectica::write_nina_sequence(offset,
        "offset", asked);
    const auto shifted_back = objectica::read_nina_sequence(shifted);
    test::check(shifted_back.size() == 3 &&
        shifted_back[1].block.start.hours == 22 &&
        shifted_back[1].block.start.minutes == 0 &&
        shifted_back[1].block.end.hours == 23 &&
        shifted_back[1].block.end.minutes == 50, "a template's offsets are "
        "not added to the times asked for");
    Json shifted_json = Json::parse(shifted);
    test::check(block_at(shifted_json, 1)["Items"]["$values"][0]["Items"]
        ["$values"][1]["MinutesOffset"] == 0, "the offset is 0 in a copy");
    // 1 block keeps its closure, being the last.
    const auto one = objectica::read_nina_sequence(
        objectica::write_nina_sequence(t, "one", {asked[0]}));
    test::check(one.size() == 1 && one[0].closure, "a single block keeps "
        "the closure part");
}

// The checks find each kind of fault in a written sequence.
void
test_checks_catch()
{
    const Nina_template t =
        objectica::read_nina_template(nina_fixture::template_text());
    const std::vector<Sequence_block> asked = three_blocks();
    const std::string good = objectica::write_nina_sequence(t, "night",
        asked);
    struct Fault {
        const char *what;
        std::function<void(Json &)> change;
    };
    const std::vector<Fault> faults = {
        {"a gain changed", [](Json &j) {
            block_at(j, 1)["Items"]["$values"][1]["Items"]["$values"][0]
                ["Gain"] = 200;
        }},
        {"a step dropped", [](Json &j) {
            block_at(j, 0)["Items"]["$values"][0]["Items"]["$values"]
                .erase(2);
        }},
        {"fields reordered", [](Json &j) {
            Json &e = block_at(j, 0)["Items"]["$values"][1]["Items"]
                ["$values"][0];
            Json moved;
            for (const char *k : {"$type", "$id"}) {
                moved[k] = e[k];
            }
            for (const auto &item : e.items()) {
                if (item.key() != "$id" && item.key() != "$type") {
                    moved[item.key()] = item.value();
                }
            }
            e = moved;
        }},
        {"an id used twice", [](Json &j) {
            block_at(j, 2)["Target"]["$id"] =
                block_at(j, 1)["Target"]["$id"];
        }},
        {"a reference forward", [](Json &j) {
            block_at(j, 0)["Items"]["$values"][1]["Conditions"]["$values"]
                [1]["SelectedProvider"]["$ref"] = block_at(j, 2)["Items"]
                ["$values"][0]["Items"]["$values"][1]["SelectedProvider"]
                ["$id"];
        }},
        {"a second time source object", [](Json &j) {
            block_at(j, 1)["Items"]["$values"][0]["Items"]["$values"][1]
                ["SelectedProvider"] = Json::object({{"$id", "9999"},
                {"$type", "NINA.Sequencer.Utility.DateTimeProvider."
                "TimeProvider, NINA.Sequencer"}});
        }},
        {"a time source reference pointing at another object", [](Json &j) {
            block_at(j, 1)["Items"]["$values"][1]["Conditions"]["$values"]
                [1]["SelectedProvider"]["$ref"] = block_at(j, 1)["Items"]
                ["$values"][0]["$id"];
        }},
        {"a step referring to another block's object", [](Json &j) {
            block_at(j, 1)["Items"]["$values"][1]["Items"]["$values"][0]
                ["Parent"]["$ref"] = block_at(j, 0)["Items"]["$values"][1]
                ["$id"];
        }},
        {"the last block without its closure", [](Json &j) {
            block_at(j, 2)["Items"]["$values"].erase(2);
        }},
        {"a start time changed", [](Json &j) {
            block_at(j, 1)["Items"]["$values"][0]["Items"]["$values"][1]
                ["Minutes"] = 5;
        }},
        {"an offset added", [](Json &j) {
            block_at(j, 1)["Items"]["$values"][1]["Conditions"]["$values"]
                [1]["MinutesOffset"] = 10;
        }},
        {"a name changed", [](Json &j) {
            block_at(j, 0)["Target"]["TargetName"] = "(2) Pallas";
        }},
        {"Center left on another place", [](Json &j) {
            block_at(j, 0)["Items"]["$values"][0]["Items"]["$values"][3]
                ["Coordinates"]["RAMinutes"] = 7;
        }},
        {"the tally kept", [](Json &j) {
            block_at(j, 0)["ExposureInfoList"]["$values"].push_back(
                Json::object({{"$type", "x"}}));
        }},
        {"an exposure longer than asked", [](Json &j) {
            block_at(j, 0)["Items"]["$values"][1]["Items"]["$values"][0]
                ["ExposureTime"] = 124.0;
        }},
        {"a block missing", [](Json &j) {
            j["Items"]["$values"][1]["Items"]["$values"].erase(1);
        }},
        {"the start area changed", [](Json &j) {
            j["Items"]["$values"][0]["Items"]["$values"][0]["Attempts"] = 3;
        }},
    };
    for (const Fault &f : faults) {
        Json j = Json::parse(good);
        f.change(j);
        const auto problems = objectica::check_nina_sequence(t, j.dump(2),
            asked);
        test::check(!problems.empty(), std::string("caught: ") + f.what);
    }
    test::check(!objectica::check_nina_sequence(t, "{", asked).empty(),
        "caught: not JSON");
}

// Templates whose time source is held outside the target block: in the
// start area (the block refers back to it), or referred to after the
// block from the end area. Both are read, and the sequence holds 1 time
// source with every reference pointing at it.
void
test_time_source_outside()
{
    const std::string wait_type = "NINA.Sequencer.SequenceItem.Utility."
        "WaitForTime, NINA.Sequencer";
    const std::string source_type = "NINA.Sequencer.Utility."
        "DateTimeProvider.TimeProvider, NINA.Sequencer";
    const std::string before = changed_template([&](Json &j) {
        Json wait = Json::object();
        wait["$id"] = "7";
        wait["$type"] = wait_type;
        wait["Hours"] = 18;
        wait["Minutes"] = 0;
        wait["MinutesOffset"] = 0;
        wait["Seconds"] = 0;
        wait["SelectedProvider"] = Json::object({{"$id", "7a"},
            {"$type", source_type}});
        wait["Parent"] = Json::object({{"$ref", "4"}});
        j["Items"]["$values"][0]["Items"]["$values"][0] = wait;
        block_at(j, 0)["Items"]["$values"][0]["Items"]["$values"][1]
            ["SelectedProvider"] = Json::object({{"$ref", "7a"}});
        block_at(j, 0)["Items"]["$values"][1]["Conditions"]["$values"][1]
            ["SelectedProvider"] = Json::object({{"$ref", "7a"}});
    });
    const std::string after = changed_template([&](Json &j) {
        Json wait = Json::object();
        wait["$id"] = "56a";
        wait["$type"] = wait_type;
        wait["Hours"] = 6;
        wait["Minutes"] = 30;
        wait["MinutesOffset"] = 0;
        wait["Seconds"] = 0;
        wait["SelectedProvider"] = Json::object({{"$ref", "26"}});
        wait["Parent"] = Json::object({{"$ref", "54"}});
        j["Items"]["$values"][2]["Items"]["$values"].push_back(wait);
    });
    for (const auto &text : {before, after}) {
        const bool first = &text == &before;
        const std::string what = first ? "time source in the start area" :
            "time source referred to from the end area";
        try {
            const Nina_template t = objectica::read_nina_template(text);
            const std::vector<Sequence_block> asked = three_blocks();
            const std::string out =
                objectica::write_nina_sequence(t, "x", asked);
            Json j = Json::parse(out);
            test::check_eq(time_sources(j), std::size_t(1), what +
                ": 1 time source");
            test::check(objectica::check_nina_sequence(t, out,
                asked).empty(), what + ": passes its checks");
            test::check_eq(objectica::read_nina_sequence(out).size(),
                std::size_t(3), what + ": 3 blocks");
        } catch (const Nina_error &e) {
            test::check(false, what + ": " + e.what());
        }
    }
}

// What write refuses to make.
void
test_write_refusals()
{
    const Nina_template t =
        objectica::read_nina_template(nina_fixture::template_text());
    const std::vector<std::function<void(std::vector<Sequence_block> &)>>
        bad = {
            [](std::vector<Sequence_block> &b) {
                b.clear();
            },
            [](std::vector<Sequence_block> &b) {
                b[0].name.clear();
            },
            [](std::vector<Sequence_block> &b) {
                b[0].exposure_s = 0.5;
            },
            [](std::vector<Sequence_block> &b) {
                b[1].count = 0;
            },
            [](std::vector<Sequence_block> &b) {
                b[2].start.hours = 24;
            },
            [](std::vector<Sequence_block> &b) {
                b[2].end.minutes = -1;
            },
            [](std::vector<Sequence_block> &b) {
                b[0].ra_deg = 400.0;
            },
        };
    int n = 0;
    for (const auto &change : bad) {
        std::vector<Sequence_block> blocks = three_blocks();
        change(blocks);
        bool threw = false;
        try {
            objectica::write_nina_sequence(t, "night", blocks);
        } catch (const Nina_error &) {
            threw = true;
        }
        test::check(threw, "refused write " + std::to_string(++n));
    }
}

// The site's own template, when OBJ_TEST_NINA_TEMPLATE names it.
void
test_site_template()
{
    const char *path = std::getenv("OBJ_TEST_NINA_TEMPLATE");
    if (path == nullptr || *path == '\0') {
        std::cout << "site template: skipped (OBJ_TEST_NINA_TEMPLATE not "
                     "set)\n";
        return;
    }
    std::ifstream in(path, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    test::check(in.good() || in.eof(), "site template read");
    const Nina_template t = objectica::read_nina_template(text.str());
    std::vector<Sequence_block> asked = three_blocks();
    const std::string out = objectica::write_nina_sequence(t, "site-test",
        asked);
    const auto back = objectica::read_nina_sequence(out);
    test::check_eq(back.size(), std::size_t(3), "site: 3 blocks");
    test::check(objectica::check_nina_sequence(t, out, asked).empty(),
        "site: passes its checks");
    std::cout << "site template: " << t.preparation_parts << " preparation, "
              << t.closure_parts << " closure parts; " << out.size()
              << " bytes for 3 blocks\n";
}

}  // namespace

// Runs the tests.
int
main()
{
    test_template_reads();
    test_template_refusals();
    test_coordinates();
    test_nina_reads_the_place();
    test_write_three();
    test_checks_catch();
    test_write_refusals();
    test_time_source_outside();
    test_site_template();
    return test::test_result();
}
