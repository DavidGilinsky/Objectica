// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/ades_test.cpp
// Purpose:       Tests of ADES as words: number printing by the ADES
//                description's rules, and the XML and PSV writers and
//                readers against text written out by hand.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The expected texts below were typed from the ADES description's layout
// (version line, '#' and '!' header lines, a line of column names, bars
// between fields) and from the MPC's sample files' shape, not made by the
// code under test. Every name and value is invented.
#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

#include "ades.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// True when calling f throws a std::exception.
template <typename F>
bool
throws(F &&f)
{
    try {
        f();
    } catch (const std::exception &) {
        return true;
    }
    return false;
}

// A file of 1 block: 5 header groups (1 with a value that needs escaping in
// XML) and 2 observations with different sets of fields. k_small_xml and
// k_small_psv below are this file written by hand.
Ades_file
small_file()
{
    Ades_file file;
    Ades_block block;
    block.context.push_back({"observatory", "", {{"mpcCode", "XXX"}}});
    block.context.push_back({"submitter", "", {{"name", "E. X. Ample"}}});
    block.context.push_back({"measurers", "",
        {{"name", "E. X. Ample"}, {"name", "A. N. Other"}}});
    block.context.push_back({"telescope", "", {{"design", "Refractor"},
        {"aperture", "0.15"}, {"detector", "CMOS"}}});
    block.context.push_back({"fundingSource", "No <one> & nothing", {}});
    Ades_record a;
    a.fields = {{"permID", "433"}, {"mode", "CMO"}, {"stn", "XXX"},
        {"obsTime", "2026-01-02T03:04:05.67Z"}, {"ra", "10.123456"},
        {"dec", "-5.123456"}, {"rmsRA", "0.15"}, {"rmsDec", "0.12"},
        {"astCat", "Gaia3"}, {"mag", "17.21"}, {"rmsMag", "0.11"},
        {"band", "G"}, {"photCat", "Gaia3"}};
    Ades_record b;
    b.fields = {{"provID", "2014 AA360"}, {"trkSub", "trk0001"},
        {"mode", "CMO"}, {"stn", "XXX"},
        {"obsTime", "2026-01-02T03:14:05.67Z"}, {"ra", "9.5"},
        {"dec", "5"}, {"astCat", "Gaia3"}, {"remarks", "a < b"}};
    block.records = {a, b};
    file.blocks.push_back(block);
    return file;
}

const char *k_small_xml =
    "<?xml version='1.0' encoding='UTF-8'?>\n"
    "<ades version=\"2022\">\n"
    "  <obsBlock>\n"
    "    <obsContext>\n"
    "      <observatory>\n"
    "        <mpcCode>XXX</mpcCode>\n"
    "      </observatory>\n"
    "      <submitter>\n"
    "        <name>E. X. Ample</name>\n"
    "      </submitter>\n"
    "      <measurers>\n"
    "        <name>E. X. Ample</name>\n"
    "        <name>A. N. Other</name>\n"
    "      </measurers>\n"
    "      <telescope>\n"
    "        <design>Refractor</design>\n"
    "        <aperture>0.15</aperture>\n"
    "        <detector>CMOS</detector>\n"
    "      </telescope>\n"
    "      <fundingSource>No &lt;one&gt; &amp; nothing</fundingSource>\n"
    "    </obsContext>\n"
    "    <obsData>\n"
    "      <optical>\n"
    "        <permID>433</permID>\n"
    "        <mode>CMO</mode>\n"
    "        <stn>XXX</stn>\n"
    "        <obsTime>2026-01-02T03:04:05.67Z</obsTime>\n"
    "        <ra>10.123456</ra>\n"
    "        <dec>-5.123456</dec>\n"
    "        <rmsRA>0.15</rmsRA>\n"
    "        <rmsDec>0.12</rmsDec>\n"
    "        <astCat>Gaia3</astCat>\n"
    "        <mag>17.21</mag>\n"
    "        <rmsMag>0.11</rmsMag>\n"
    "        <band>G</band>\n"
    "        <photCat>Gaia3</photCat>\n"
    "      </optical>\n"
    "      <optical>\n"
    "        <provID>2014 AA360</provID>\n"
    "        <trkSub>trk0001</trkSub>\n"
    "        <mode>CMO</mode>\n"
    "        <stn>XXX</stn>\n"
    "        <obsTime>2026-01-02T03:14:05.67Z</obsTime>\n"
    "        <ra>9.5</ra>\n"
    "        <dec>5</dec>\n"
    "        <astCat>Gaia3</astCat>\n"
    "        <remarks>a &lt; b</remarks>\n"
    "      </optical>\n"
    "    </obsData>\n"
    "  </obsBlock>\n"
    "</ades>\n";

const char *k_small_psv =
    "# version=2022\n"
    "# observatory\n"
    "! mpcCode XXX\n"
    "# submitter\n"
    "! name E. X. Ample\n"
    "# measurers\n"
    "! name E. X. Ample\n"
    "! name A. N. Other\n"
    "# telescope\n"
    "! design Refractor\n"
    "! aperture 0.15\n"
    "! detector CMOS\n"
    "# fundingSource No <one> & nothing\n"
    "permID|provID    |trkSub |mode|stn|obsTime                |ra       "
    "|dec      |rmsRA|rmsDec|astCat|mag  |rmsMag|band|photCat|remarks\n"
    "433   |          |       |CMO |XXX|2026-01-02T03:04:05.67Z|10.123456"
    "|-5.123456|0.15 |0.12  |Gaia3 |17.21|0.11  |G   |Gaia3  |\n"
    "      |2014 AA360|trk0001|CMO |XXX|2026-01-02T03:14:05.67Z|9.5      "
    "|5        |     |      |Gaia3 |     |      |    |       |a < b\n";

// True when 2 files have the same version, blocks, header groups and fields, in
// the same order.
bool
same(const Ades_file &a, const Ades_file &b)
{
    if (a.version != b.version || a.blocks.size() != b.blocks.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.blocks.size(); ++i) {
        const Ades_block &x = a.blocks[i];
        const Ades_block &y = b.blocks[i];
        if (x.kind != y.kind || x.context.size() != y.context.size() ||
            x.records.size() != y.records.size()) {
            return false;
        }
        for (std::size_t g = 0; g < x.context.size(); ++g) {
            if (x.context[g].name != y.context[g].name ||
                x.context[g].value != y.context[g].value ||
                x.context[g].children != y.context[g].children) {
                return false;
            }
        }
        for (std::size_t r = 0; r < x.records.size(); ++r) {
            if (x.records[r].fields != y.records[r].fields) {
                return false;
            }
        }
    }
    return true;
}

// Number printing: an uncertainty to 2 significant figures with no exponent,
// the decimals a value takes from its uncertainty, fixed printing with no
// negative zero, and the counting of significant figures and decimals in a
// text. Values of 0 or less are refused.
void
test_numbers()
{
    // 2 significant figures, never an exponent, never 0.
    const struct {
        double value;
        const char *text;
    } rows[] = {{0.15, "0.15"}, {0.1549, "0.15"}, {0.0996, "0.10"},
        {0.996, "1.0"}, {1.234, "1.2"}, {12.34, "12"}, {123.4, "120"},
        {0.0031, "0.0031"}, {0.95, "0.95"}, {9.96, "10"}, {0.1, "0.10"},
        {5.0, "5.0"}, {0.00012, "0.00012"}};
    for (const auto &row : rows) {
        test::check_eq(ades_uncertainty(row.value), std::string(row.text),
            std::string("uncertainty ") + row.text);
    }
    test::check(throws([] { ades_uncertainty(0.0); }) &&
        throws([] { ades_uncertainty(-1.0); }),
        "an uncertainty of 0 or less is refused");

    // "observations reported in degrees that have accuracies in the range
    // 0.036-0.36 arcsec would reasonably be reported with six significant
    // figures past the decimal point", and "photometry with magnitude
    // uncertainties in the range 0.1-1.0 ... to the nearest 0.01 mag".
    test::check_eq(ades_decimals(0.1 / 3600.0, 9), 6, "0.1 arcsecond: 6");
    test::check_eq(ades_decimals(0.037 / 3600.0, 9), 6, "0.037: 6");
    test::check_eq(ades_decimals(0.35 / 3600.0, 9), 6, "0.35: 6");
    test::check_eq(ades_decimals(0.035 / 3600.0, 9), 7, "0.035: 7");
    test::check_eq(ades_decimals(0.37 / 3600.0, 9), 5, "0.37: 5");
    test::check_eq(ades_decimals(0.5, 3), 2, "0.5 magnitude: 2");
    test::check_eq(ades_decimals(0.11, 3), 2, "0.11 magnitude: 2");
    test::check_eq(ades_decimals(0.1, 3), 2, "0.1 magnitude: 2");
    test::check_eq(ades_decimals(0.05, 3), 3, "0.05 magnitude: 3");
    test::check_eq(ades_decimals(0.001, 3), 3, "held to the most allowed");
    test::check_eq(ades_decimals(500.0, 3), 0, "never under 0");
    test::check(throws([] { ades_decimals(0.0, 3); }),
        "a sigma of 0 is refused");

    test::check_eq(ades_fixed(10.5, 2), std::string("10.50"), "fixed");
    test::check_eq(ades_fixed(-0.001, 2), std::string("0.00"),
        "no negative zero");
    test::check_eq(ades_fixed(-5.126, 2), std::string("-5.13"),
        "negative kept");

    test::check_eq(significant_figures("0.15"), 2, "0.15 has 2");
    test::check_eq(significant_figures("0.150"), 3, "0.150 has 3");
    test::check_eq(significant_figures("0.012"), 2, "0.012 has 2");
    test::check_eq(significant_figures("12"), 2, "12 has 2");
    test::check_eq(significant_figures("120"), 2, "120 has 2");
    test::check_eq(significant_figures("1.20"), 3, "1.20 has 3");
    test::check_eq(significant_figures("10.0"), 3, "10.0 has 3");
    test::check_eq(significant_figures("0"), 0, "0 has none");
    test::check_eq(significant_figures("1e-3"), 0, "an exponent is not "
        "a plain number");
    test::check_eq(decimals_of("12.345"), 3, "decimals");
    test::check_eq(decimals_of("12"), 0, "no decimals");
}

// ades_time rounds to the decimals asked for, carrying into the next year,
// writes no point with 0 decimals, and refuses more than 6.
void
test_time()
{
    const Utc_time when = *parse_utc("2026-12-31T23:59:59.996");
    test::check_eq(ades_time(when, 2),
        std::string("2027-01-01T00:00:00.00Z"),
        "rounding carries into the next year");
    test::check_eq(ades_time(when, 3),
        std::string("2026-12-31T23:59:59.996Z"), "3 decimals");
    test::check_eq(ades_time(when, 0), std::string("2027-01-01T00:00:00Z"),
        "no decimals, no point");
    test::check(throws([&] { ades_time(when, 7); }),
        "more than 6 decimals is refused");
}

// The small file is written as XML and as PSV character for character as the
// hand-typed texts.
void
test_write()
{
    test::check_eq(write_ades_xml(small_file()), std::string(k_small_xml),
        "the XML, character for character");
    test::check_eq(write_ades_psv(small_file()), std::string(k_small_psv),
        "the PSV, character for character");
}

// The hand-typed XML and PSV read back as the small file. A PSV of another
// layout (other padding and column order, Windows line ends, 2 blocks) is read,
// malformed PSV and XML are refused, and blanks about an XML value are dropped.
void
test_read()
{
    test::check(same(read_ades_xml(k_small_xml), small_file()),
        "the XML reads back as the file");
    test::check(same(read_ades_psv(k_small_psv), small_file()),
        "the PSV reads back as the file");
    test::check_eq(write_ades_xml(read_ades_psv(k_small_psv)),
        std::string(k_small_xml), "PSV to XML gives the same XML");

    // A PSV laid out by someone else: other padding, columns in another
    // order after the identifiers, a blank line, Windows line ends, and 2
    // blocks.
    const std::string other =
        "# version=2022\r\n"
        "# observatory\r\n"
        "! mpcCode  ZZ9\r\n"
        "# submitter\r\n"
        "!name A. B. Cee\r\n"
        "\r\n"
        "permID |mode|stn |astCat|obsTime             |ra |dec\r\n"
        "   1234| CCD|ZZ9 | Gaia2|2026-01-01T00:00:00Z| 1 | +2\r\n"
        "# observatory\r\n"
        "! mpcCode ZZ9\r\n"
        "trkSub|mode|stn|obsTime|ra|dec|astCat\r\n"
        "abc|CCD|ZZ9|2026-01-01T00:00:00Z|1|2|Gaia2\r\n";
    const Ades_file read = read_ades_psv(other);
    test::check_eq(read.blocks.size(), std::size_t(2), "2 blocks");
    test::check_eq(*read.blocks[0].group("observatory")->child("mpcCode"),
        std::string("ZZ9"), "a header value, blanks trimmed");
    test::check_eq(*read.blocks[0].group("submitter")->child("name"),
        std::string("A. B. Cee"), "a '!' line with no blank after it");
    test::check_eq(read.blocks[0].records.size(), std::size_t(1),
        "1 observation in the first block");
    test::check_eq(read.blocks[0].records[0].get("permID"),
        std::string("1234"), "a right-justified value");
    test::check_eq(read.blocks[0].records[0].get("dec"), std::string("+2"),
        "a value is kept as written");
    test::check_eq(read.blocks[1].records[0].get("trkSub"),
        std::string("abc"), "the second block has its own columns");
    test::check(read.blocks[0].records[0].find("trkSub") == nullptr,
        "a field the block does not have is absent");

    test::check(throws([] { read_ades_psv("permID|stn\n1|XXX\n"); }),
        "PSV with no version line is refused");
    test::check(throws([] {
        read_ades_psv("# version=2022\n# observatory\n! mpcCode XXX\n"
            "permID|stn\n1|XXX|extra\n");
    }), "a line with more fields than columns is refused");
    test::check(throws([] {
        read_ades_psv("# version=2022\n! mpcCode XXX\n");
    }), "a '!' line before any '#' line is refused");
    test::check(throws([] {
        read_ades_psv("# version=2022\n# observatory\n! mpcCode XXX\n"
            "1|XXX\n");
    }), "an observation before the column names is refused");

    test::check(throws([] {
        read_ades_psv("# version=2022\n#\n! mpcCode XXX\n");
    }), "a '#' line with no element name is refused");
    test::check(throws([] { read_ades_xml("<ades version='2022'>"); }),
        "XML that is not well formed is refused");
    test::check(throws([] { read_ades_xml("<other/>"); }),
        "another root element is refused");
    test::check(throws([] {
        read_ades_xml("<ades version='2022'><obsBlock><obsData>"
            "<optical><stn>XXX</stn></optical><radar><stn>XXX</stn></radar>"
            "</obsData></obsBlock></ades>");
    }), "2 kinds of observation in 1 block are refused");
    const Ades_file old = read_ades_xml("<ades version='2017'><obsBlock>"
        "<obsContext><fundingSource> A fund </fundingSource></obsContext>"
        "<obsData><optical><ra> +0.1 </ra></optical></obsData></obsBlock>"
        "</ades>");
    test::check_eq(old.version, std::string("2017"), "the version is read");
    test::check_eq(old.blocks[0].group("fundingSource")->value,
        std::string("A fund"), "a group with a value and no children");
    test::check_eq(old.blocks[0].records[0].get("ra"), std::string("+0.1"),
        "blanks about a value are dropped and the rest kept");
}

// PSV columns follow the schema's order with unknown fields last, and
// ades_optical_order holds the fields in the order checked here.
void
test_order()
{
    // Fields the schema does not know go after the ones it does, and the
    // known ones take the schema's order whatever order a record has.
    Ades_file file;
    Ades_block block;
    block.context.push_back({"observatory", "", {{"mpcCode", "XXX"}}});
    Ades_record r;
    r.fields = {{"zzz", "1"}, {"dec", "2"}, {"permID", "3"}, {"ra", "4"}};
    block.records.push_back(r);
    file.blocks.push_back(block);
    const std::string psv = write_ades_psv(file);
    test::check(psv.find("permID|ra|dec|zzz\n") != std::string::npos,
        "PSV columns in the schema's order, the unknown last");
    const std::vector<std::string> &order = ades_optical_order();
    const auto at = [&](const char *name) {
        return std::find(order.begin(), order.end(), name) - order.begin();
    };
    test::check(at("permID") < at("trkSub") && at("trkSub") < at("mode") &&
        at("stn") < at("obsTime") && at("obsTime") < at("ra") &&
        at("rmsDec") < at("astCat") && at("astCat") < at("mag") &&
        at("photCat") < at("exp") && at("exp") < at("rmsFit") &&
        at("rmsFit") < at("nStars") && at("nStars") < at("uncTime") &&
        at("uncTime") < at("notes") && at("notes") < at("remarks"),
        "the order of submit.xsd's OpticalType");
}

}  // namespace

// Runs the tests of number and time printing, writing, reading and field order.
// Takes no arguments.
int
main()
{
    test_numbers();
    test_time();
    test_write();
    test_read();
    test_order();
    return test::test_result();
}
