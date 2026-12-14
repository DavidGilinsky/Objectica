// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/ades_check_test.cpp
// Purpose:       Tests of the 2 layers of checking an ADES file: 1 fault at
//                a time against the MPC's rules, and, when the MPC's
//                schema is at hand, the schema through libxml2.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// argv[1] is config/ades_values.json. The schema tests run only when the
// environment variable OBJ_TEST_ADES_XSD names submit.xsd, which is not in
// the repository; 'objectica data fetch ades' fetches it. Every name and
// value is invented.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "ades.hpp"
#include "ades_check.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// An optical observation of a numbered object with every field the rules ask
// for; only the identifier, time and right ascension vary.
Ades_record
observation(const std::string &id, const std::string &time,
    const std::string &ra)
{
    Ades_record r;
    r.fields = {{"permID", id}, {"mode", "CMO"}, {"stn", "XXX"},
        {"obsTime", time}, {"ra", ra}, {"dec", "-5.123456"},
        {"rmsRA", "0.15"}, {"rmsDec", "0.12"}, {"astCat", "Gaia3"},
        {"mag", "17.21"}, {"rmsMag", "0.11"}, {"band", "G"},
        {"photCat", "Gaia3"}};
    return r;
}

// 2 objects, 3 positions each on 1 night, 10 minutes apart.
Ades_file
good_file()
{
    Ades_file file;
    Ades_block block;
    block.context.push_back({"observatory", "", {{"mpcCode", "XXX"}}});
    block.context.push_back({"submitter", "", {{"name", "E. X. Ample"}}});
    block.context.push_back({"measurers", "", {{"name", "E. X. Ample"}}});
    block.context.push_back({"telescope", "", {{"design", "Refractor"},
        {"aperture", "0.15"}, {"detector", "CMOS"}}});
    block.records = {
        observation("433", "2026-01-02T03:04:05.67Z", "10.123456"),
        observation("433", "2026-01-02T03:14:05.67Z", "10.124456"),
        observation("433", "2026-01-02T03:24:05.67Z", "10.125456"),
        observation("1036", "2026-01-02T03:04:05.67Z", "11.123456"),
        observation("1036", "2026-01-02T03:14:05.67Z", "11.124456"),
        observation("1036", "2026-01-02T03:24:05.67Z", "11.125456")};
    file.blocks.push_back(block);
    return file;
}

// Sets a field's value, adding the field at the end when the record has none of
// that name.
void
set_field(Ades_record &record, const std::string &name,
    const std::string &value)
{
    for (auto &f : record.fields) {
        if (f.first == name) {
            f.second = value;
            return;
        }
    }
    record.fields.emplace_back(name, value);
}

// Removes the first field of that name, if there is one.
void
drop_field(Ades_record &record, const std::string &name)
{
    for (std::size_t i = 0; i < record.fields.size(); ++i) {
        if (record.fields[i].first == name) {
            record.fields.erase(record.fields.begin() +
                static_cast<long>(i));
            return;
        }
    }
}

// How many findings of that severity hold the words.
long
count(const std::vector<Ades_finding> &findings, bool error,
    const std::string &words)
{
    long n = 0;
    for (const Ades_finding &f : findings) {
        if (f.error == error && f.text.find(words) != std::string::npos) {
            ++n;
        }
    }
    return n;
}

// How many findings are errors.
long
errors_in(const std::vector<Ades_finding> &findings)
{
    long n = 0;
    for (const Ades_finding &f : findings) {
        n += f.error ? 1 : 0;
    }
    return n;
}

// The shipped lists hold the modes, bands, catalogs and notes expected, with a
// band's allowed and deprecated marks, and a text of empty lists is refused.
void
test_values(const Ades_values &values)
{
    test::check(find_code(values.modes, "CMO") != nullptr &&
        find_code(values.modes, "CCD") != nullptr &&
        find_code(values.modes, "ZZZ") == nullptr, "modes: CMO and CCD");
    const Ades_code *g = find_code(values.bands, "G");
    const Ades_code *c = find_code(values.bands, "C");
    const Ades_code *n = find_code(values.bands, "N");
    test::check(g != nullptr && g->allowed && !g->deprecated,
        "band G is allowed and current");
    test::check(c != nullptr && c->allowed && c->deprecated,
        "band C is deprecated");
    test::check(n != nullptr && !n->allowed, "band N is not allowed");
    test::check(find_code(values.catalogs, "Gaia3") != nullptr &&
        find_code(values.catalogs, "Gaia3E") != nullptr &&
        !find_code(values.catalogs, "Gaia3")->deprecated,
        "catalogs: both third Gaia releases");
    test::check(find_code(values.notes, "K") != nullptr, "note K");
    test::check(!values.generated.empty(), "the lists carry their date");

    bool refused = false;
    try {
        parse_ades_values("{\"modes\": [], \"catalogs\": [], "
            "\"bands\": [], \"notes\": []}");
    } catch (const std::runtime_error &) {
        refused = true;
    }
    test::check(refused, "empty lists are refused");
}

// is_mpc_name accepts initials followed by a family name and refuses a full
// given name, a suffix, stray blanks and the other forms listed.
void
test_names()
{
    for (const char *good : {"E. X. Ample", "A. Other", "J.-P. De La Tour",
        "E. O'Neil-Smith"}) {
        test::check(is_mpc_name(good), std::string("a name: ") + good);
    }
    for (const char *bad : {"Example", "Eve Ample", "E.X. Ample 2",
        "E. Ample ", "E.  Ample", "Ample E.", "E.", "", "E. Ample Jr."}) {
        test::check(!is_mpc_name(bad), std::string("not a name: '") + bad +
            "'");
    }
}

// tracklets_of numbers times in seconds so that a gap of more than 12 hours
// starts a new tracklet, whatever order the times come in.
void
test_tracklets()
{
    const std::vector<int> t = tracklets_of({90000.0, 0.0, 600.0,
        90600.0, 43000.0, 200000.0});
    test::check(t == std::vector<int>({1, 0, 0, 1, 0, 2}),
        "a gap of more than 12 hours starts a tracklet");
}

// A good file draws no finding. Then 1 fault at a time is planted in it and
// must draw the named error or warning, a warning never coming with an error.
// Last, cases that must not be flagged: close positions through different
// filters or far apart on the sky, track names that are no designation, and 2
// nights of 1 object once they have track names.
void
test_rules(const Ades_values &values)
{
    test::check_eq(check_ades_rules(good_file(), values).size(),
        std::size_t(0), "a good file draws nothing");

    struct Case {
        const char *what;
        std::function<void(Ades_file &)> break_it;
        bool error;
        const char *words;
    };
    const std::vector<Case> cases = {
        {"version 2017", [](Ades_file &f) { f.version = "2017"; }, true,
            "takes 2022 only"},
        {"an unlisted mode", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "mode", "ZZZ");
        }, true, "mode 'ZZZ' is not in the MPC's list"},
        {"a deprecated band", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "band", "C");
        }, true, "band 'C' is deprecated"},
        {"a band not allowed", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "band", "N");
        }, true, "band 'N' is not allowed"},
        {"an unlisted band", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "band", "Q9");
        }, true, "band 'Q9' is not in the MPC's list"},
        {"an unlisted catalog", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "astCat", "Gaia9");
        }, true, "astCat 'Gaia9' is not in the MPC's list"},
        {"an unlisted photometric catalog", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "photCat", "Mine");
        }, true, "photCat 'Mine' is not in the MPC's list"},
        {"a deprecated catalog", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "astCat", "AC");
        }, false, "astCat 'AC' is marked deprecated"},
        {"an unlisted note", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "notes", "K1");
        }, true, "note '1' is not in the MPC's list"},
        {"stn unlike the header", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "stn", "ZZ9");
        }, true, "stn is 'ZZ9' and the header's code is 'XXX'"},
        {"3 significant figures", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "rmsRA", "0.153");
        }, true, "rmsRA '0.153' shows more than 2 significant figures"},
        {"3 significant figures of magnitude", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "rmsMag", "0.110");
        }, true, "rmsMag '0.110' shows more than 2"},
        {"an uncertainty of 0", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "rmsDec", "0");
        }, true, "rmsDec '0' is not a number above 0"},
        {"a single position", [](Ades_file &f) {
            f.blocks[0].records.erase(f.blocks[0].records.begin() + 4,
                f.blocks[0].records.end());
        }, true, "1036 has a single position on a night"},
        {"2 positions", [](Ades_file &f) {
            f.blocks[0].records.pop_back();
        }, false, "1036 has 2 positions on a night"},
        {"the same time twice", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "obsTime",
                "2026-01-02T03:04:05.67Z");
        }, true, "observations 1 and 2 have the same time"},
        {"a near-duplicate", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "obsTime",
                "2026-01-02T03:04:09.67Z");
            set_field(f.blocks[0].records[1], "ra", "10.123656");
        }, true, "within 5 seconds and 2 arcseconds"},
        {"a submitter's full given name", [](Ades_file &f) {
            f.blocks[0].context[1].children[0].second = "Eve Ample";
        }, true, "submitter name is 'Eve Ample'"},
        {"an address in a comment", [](Ades_file &f) {
            f.blocks[0].context.push_back({"comment", "",
                {{"line", "write to someone@example.org"}}});
        }, true, "holds '@'"},
        {"a bar in a value", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "remarks", "a | b");
        }, true, "holds '|'"},
        {"an empty value", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "remarks", "");
        }, true, "remarks is empty"},
        {"a location on a fixed site", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "sys", "WGS84");
        }, true, "a fixed site gives no location"},
        {"a track name like a packed designation", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "trkSub", "K23A00B");
        }, true, "trkSub 'K23A00B' has the form of an MPC designation"},
        {"a track name like a number", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "trkSub", "00001");
        }, true, "trkSub '00001' has the form of an MPC designation"},
        {"a track name like a packed large number", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "trkSub", "~0023");
        }, true, "trkSub '~0023' has the form of an MPC designation"},
        {"a track name like an unpacked designation with no blank",
            [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "trkSub", "2023AB");
        }, true, "trkSub '2023AB' has the form of an MPC designation"},
        {"a track name that is a bare number", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "trkSub", "620127");
        }, true, "trkSub '620127' has the form of an MPC designation"},
        {"no identity", [](Ades_file &f) {
            drop_field(f.blocks[0].records[1], "permID");
        }, true, "no permID, provID or trkSub"},
        {"a time that is none", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "obsTime", "last night");
        }, true, "obsTime 'last night' is not a time"},
        {"too many decimals of right ascension", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "ra", "10.12445678");
        }, false, "ra has more decimals than an uncertainty of 0.15"},
        {"too many decimals of declination", [](Ades_file &f) {
            set_field(f.blocks[0].records[1], "dec", "-5.1234567");
        }, false, "dec has more decimals than an uncertainty of 0.12"},
        {"no telescope", [](Ades_file &f) {
            f.blocks[0].context.pop_back();
        }, true, "the header has no telescope design"},
        {"no observatory code", [](Ades_file &f) {
            f.blocks[0].context.erase(f.blocks[0].context.begin());
        }, true, "the header has no observatory code"},
        {"no observations", [](Ades_file &f) {
            f.blocks[0].records.clear();
        }, true, "no observations"},
    };
    for (const Case &c : cases) {
        Ades_file file = good_file();
        c.break_it(file);
        const std::vector<Ades_finding> found =
            check_ades_rules(file, values);
        test::check(count(found, c.error, c.words) >= 1,
            std::string(c.what) + (c.error ? " is an error" :
            " draws a warning"));
        if (!c.error) {
            test::check_eq(errors_in(found), 0L, std::string(c.what) +
                " is not an error");
        }
    }

    // What must not be flagged.
    {
        Ades_file file = good_file();
        set_field(file.blocks[0].records[1], "obsTime",
            "2026-01-02T03:04:09.67Z");
        set_field(file.blocks[0].records[1], "ra", "10.123656");
        set_field(file.blocks[0].records[1], "fltr", "R");
        test::check_eq(count(check_ades_rules(file, values), true,
            "within 5 seconds"), 0L,
            "2 close positions through different filters are not "
            "duplicates");
    }
    {
        Ades_file file = good_file();
        set_field(file.blocks[0].records[1], "obsTime",
            "2026-01-02T03:04:09.67Z");
        set_field(file.blocks[0].records[1], "ra", "10.125456");
        test::check_eq(count(check_ades_rules(file, values), true,
            "within 5 seconds"), 0L,
            "4 seconds and 7 arcseconds apart is not a duplicate");
    }
    {
        // Track names that are no designation, of the kinds Objectica
        // writes and people use.
        for (const char *name : {"trk0001", "aa", "A123", "obj_12",
            "2023x", "night2"}) {
            Ades_file file = good_file();
            for (int i = 0; i < 3; ++i) {
                set_field(file.blocks[0].records[
                    static_cast<std::size_t>(i)], "trkSub", name);
            }
            test::check_eq(count(check_ades_rules(file, values), true,
                "has the form of an MPC designation"), 0L,
                std::string("track name '") + name + "' is accepted");
        }
    }
    {
        // Near the pole 0.002 degree of right ascension is 1.25
        // arcseconds on the sky, so 2 positions 4 seconds apart are
        // duplicates there though the same numbers at the equator are
        // not.
        Ades_file file = good_file();
        for (int i = 0; i < 3; ++i) {
            Ades_record &r =
                file.blocks[0].records[static_cast<std::size_t>(i)];
            set_field(r, "dec", "80.00000");
            set_field(r, "ra", i == 0 ? "10.1000" : i == 1 ? "10.1020" :
                "10.2000");
        }
        set_field(file.blocks[0].records[1], "obsTime",
            "2026-01-02T03:04:09.67Z");
        test::check_eq(count(check_ades_rules(file, values), true,
            "within 5 seconds"), 1L,
            "separation on the sky, with the cosine of declination");
    }
    {
        // 2 nights of 1 object: a warning without track names, nothing
        // with them.
        Ades_file file = good_file();
        for (int i = 3; i < 6; ++i) {
            set_field(file.blocks[0].records[static_cast<std::size_t>(i)],
                "permID", "433");
            set_field(file.blocks[0].records[static_cast<std::size_t>(i)],
                "obsTime", std::string("2026-01-04T03:") +
                (i == 3 ? "04" : i == 4 ? "14" : "24") + ":05.67Z");
        }
        const std::vector<Ades_finding> bare =
            check_ades_rules(file, values);
        test::check(count(bare, false, "433 is here on 2 nights with no "
            "trkSub") == 1 && errors_in(bare) == 0,
            "2 nights with no track names draw a warning");
        for (int i = 0; i < 6; ++i) {
            Ades_record &r =
                file.blocks[0].records[static_cast<std::size_t>(i)];
            r.fields.insert(r.fields.begin() + 1, {"trkSub", i < 3 ?
                "trk0001" : "trk0002"});
        }
        test::check_eq(check_ades_rules(file, values).size(),
            std::size_t(0), "2 nights with track names draw nothing");
    }
}

// The MPC's schema passes the good file as XML and refuses it with each of 9
// faults planted in the text, refuses XML that is not well formed, and a schema
// file that is absent throws.
void
test_schema(const std::string &schema)
{
    const std::string good = write_ades_xml(good_file());
    const std::vector<std::string> none = check_ades_schema(good, schema);
    test::check(none.empty(), "the schema passes a good file" +
        (none.empty() ? std::string() : ": " + none.front()));

    const struct {
        const char *what;
        const char *from;
        const char *to;
    } faults[] = {
        {"version 2017", "version=\"2022\"", "version=\"2017\""},
        {"a '+' on right ascension", "<ra>10.123456</ra>",
            "<ra>+10.123456</ra>"},
        {"an uncertainty of 0", "<rmsRA>0.15</rmsRA>", "<rmsRA>0</rmsRA>"},
        {"7 decimals of a second", "03:04:05.67Z", "03:04:05.6712345Z"},
        {"a field out of order", "<mode>CMO</mode>\n        <stn>XXX</stn>",
            "<stn>XXX</stn>\n        <mode>CMO</mode>"},
        {"a field a submission may not hold", "<mode>CMO</mode>",
            "<mode>CMO</mode><prog>01</prog>"},
        {"no telescope", "<telescope>", "<telescopes>"},
        {"a magnitude with no band", "<band>G</band>", ""},
        {"a declination past the pole", "<dec>-5.123456</dec>",
            "<dec>-95.123456</dec>"},
    };
    for (const auto &fault : faults) {
        std::string text = good;
        const std::size_t at = text.find(fault.from);
        test::check(at != std::string::npos, std::string("fault '") +
            fault.what + "' can be planted");
        if (at == std::string::npos) {
            continue;
        }
        text.replace(at, std::string(fault.from).size(), fault.to);
        if (std::string(fault.what) == "no telescope") {
            const std::size_t close = text.find("</telescope>");
            text.replace(close, 12, "</telescopes>");
        }
        test::check(!check_ades_schema(text, schema).empty(),
            std::string("the schema refuses ") + fault.what);
    }
    test::check(!check_ades_schema("<ades version=\"2022\">", schema)
        .empty(), "XML that is not well formed is refused");

    bool threw = false;
    try {
        check_ades_schema(good, schema + ".absent");
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a schema that is not there is an error, not a "
        "pass");
}

// The lists as the MPC's API answers them take the place of the shipped
// ones, and bring the observatory codes.
void
test_mpc_lists(const Ades_values &shipped)
{
    Ades_values values = shipped;
    take_mpc_lists(values,
        "{\"response\": [{\"allowed\": true, \"band\": \"G\", "
        "\"deprecated\": true}, {\"allowed\": true, \"band\": \"Q9\", "
        "\"deprecated\": false}]}",
        "{\"response\": [{\"ades_code\": \"Gaia9\", \"deprecated\": "
        "false}]}",
        "{\"Z99\": {\"obscode\": \"Z99\"}, \"000\": {\"obscode\": "
        "\"000\"}}");
    test::check(values.bands.size() == 2 && find_code(values.bands, "G")
        ->deprecated && find_code(values.bands, "Q9") != nullptr,
        "the fetched bands replace the shipped ones");
    test::check(values.catalogs.size() == 1 &&
        find_code(values.catalogs, "Gaia9") != nullptr,
        "the fetched catalogs replace the shipped ones");
    test::check(values.stations.size() == 2 && values.modes.size() ==
        shipped.modes.size() && values.notes.size() == shipped.notes.size(),
        "the codes are taken; modes and notes stay");
    // Under those lists the good file's band and catalog are faults.
    const std::vector<Ades_finding> found =
        check_ades_rules(good_file(), values);
    test::check(count(found, true, "band 'G' is deprecated") == 6 &&
        count(found, true, "astCat 'Gaia3' is not in the MPC's list") == 6,
        "the rules judge by the lists taken");

    // Station codes: XXX always passes; another must be on the list.
    Ades_values coded = shipped;
    take_mpc_lists(coded, "", "", "{\"Z99\": {\"obscode\": \"Z99\"}}");
    test::check(coded.bands.size() == shipped.bands.size(),
        "an empty text leaves its list as it was");
    test::check_eq(check_ades_rules(good_file(), coded).size(),
        std::size_t(0), "XXX needs no place on the list");
    Ades_file file = good_file();
    file.blocks[0].context[0].children[0].second = "Z99";
    for (Ades_record &r : file.blocks[0].records) {
        set_field(r, "stn", "Z99");
    }
    test::check_eq(check_ades_rules(file, coded).size(), std::size_t(0),
        "a listed code passes");
    file.blocks[0].context[0].children[0].second = "Q00";
    for (Ades_record &r : file.blocks[0].records) {
        set_field(r, "stn", "Q00");
    }
    test::check(count(check_ades_rules(file, coded), true,
        "'Q00' is not an observatory code the MPC lists") == 1,
        "an unlisted code is an error");
    test::check(count(check_ades_rules(file, shipped), true,
        "not an observatory code") == 0,
        "with no list at hand the code is not judged");
    bool threw = false;
    try {
        take_mpc_lists(coded, "<html>", "", "");
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a text that is no list is refused");
}

// The path from a schema file to a verdict, with a stand-in schema written
// here: it knows the root element and the version and nothing else. This
// runs everywhere; the MPC's own schema is tested above when present.
void
test_schema_plumbing(const std::string &folder)
{
    const std::string path = folder + "/ades_check_test_standin.xsd";
    {
        std::ofstream out(path);
        out << "<xsd:schema xmlns:xsd=\"http://www.w3.org/2001/XMLSchema\">"
            "<xsd:simpleType name=\"VersionType\"><xsd:restriction "
            "base=\"xsd:string\"><xsd:enumeration value=\"2022\"/>"
            "</xsd:restriction></xsd:simpleType>"
            "<xsd:complexType name=\"ADESType\"><xsd:sequence>"
            "<xsd:any processContents=\"skip\" minOccurs=\"1\" "
            "maxOccurs=\"unbounded\"/></xsd:sequence><xsd:attribute "
            "name=\"version\" type=\"VersionType\" use=\"required\"/>"
            "</xsd:complexType><xsd:element name=\"ades\" "
            "type=\"ADESType\"/></xsd:schema>\n";
    }
    const std::string good = write_ades_xml(good_file());
    test::check(check_ades_schema(good, path).empty(),
        "a stand-in schema passes a file it should");
    std::string old = good;
    old.replace(old.find("version=\"2022\""), 14, "version=\"2017\"");
    const std::vector<std::string> refused = check_ades_schema(old, path);
    test::check(refused.size() == 1 && refused[0].find("2017") !=
        std::string::npos, "it refuses version 2017 and says why");
    test::check(!check_ades_schema("<ades version=\"2022\"/>", path)
        .empty(), "it refuses a file with nothing in it");
    test::check(!check_ades_schema("<other version=\"2022\"><a/></other>",
        path).empty(), "it refuses another root element");
    bool threw = false;
    try {
        check_ades_schema(good, path + ".absent");
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a schema that is not there is an error, not a "
        "pass");
    {
        std::ofstream out(path);
        out << "<html>Sorry: Page not Found</html>\n";
    }
    threw = false;
    try {
        check_ades_schema(good, path);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a file that is not a schema is an error, not a "
        "pass");
    std::remove(path.c_str());
}

}  // namespace

// Runs the rule tests with the lists in argv[1], the stand-in schema test in
// the folder argv[2] (the current one by default), and the tests of the MPC's
// schema when OBJ_TEST_ADES_XSD names it.
int
main(int argc, char **argv)
{
    if (argc < 2) {
        std::cerr << "usage: ades_check_test <ades_values.json>\n";
        return 2;
    }
    const Ades_values values = load_ades_values(argv[1]);
    test_values(values);
    test_names();
    test_tracklets();
    test_rules(values);
    test_mpc_lists(values);
    test_schema_plumbing(argc > 2 ? argv[2] : ".");
    const char *schema = std::getenv("OBJ_TEST_ADES_XSD");
    if (schema != nullptr && *schema != '\0') {
        test_schema(schema);
    } else {
        std::cout << "schema tests skipped: OBJ_TEST_ADES_XSD is not set\n";
    }
    return test::test_result();
}
