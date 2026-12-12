// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/report/ades.cpp
// Purpose:       Writing and reading ADES as XML and PSV, and printing
//                numbers the way ADES asks. See ades.hpp.
// Created:       2026-12-12
// Last Modified: 2026-12-12
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "ades.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <stdexcept>

#include <libxml/parser.h>
#include <libxml/tree.h>

namespace objectica {

namespace {

std::string
trimmed(const std::string &text)
{
    const char *blanks = " \t\r\n";
    const std::size_t first = text.find_first_not_of(blanks);
    if (first == std::string::npos) {
        return std::string();
    }
    const std::size_t last = text.find_last_not_of(blanks);
    return text.substr(first, last - first + 1);
}

std::string
xml_escaped(const std::string &text)
{
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
        case '&':
            out += "&amp;";
            break;
        case '<':
            out += "&lt;";
            break;
        case '>':
            out += "&gt;";
            break;
        default:
            out += c;
        }
    }
    return out;
}

void
element(std::string &out, int level, const std::string &name,
    const std::string &value)
{
    out.append(static_cast<std::size_t>(2 * level), ' ');
    out += "<" + name + ">" + xml_escaped(value) + "</" + name + ">\n";
}

void
open_tag(std::string &out, int level, const std::string &name)
{
    out.append(static_cast<std::size_t>(2 * level), ' ');
    out += "<" + name + ">\n";
}

void
close_tag(std::string &out, int level, const std::string &name)
{
    out.append(static_cast<std::size_t>(2 * level), ' ');
    out += "</" + name + ">\n";
}

int
order_of(const std::string &field)
{
    const std::vector<std::string> &order = ades_optical_order();
    const auto at = std::find(order.begin(), order.end(), field);
    return at == order.end() ? -1 : static_cast<int>(at - order.begin());
}

std::string
node_text(xmlNodePtr node)
{
    xmlChar *content = xmlNodeGetContent(node);
    std::string text;
    if (content != nullptr) {
        text = reinterpret_cast<const char *>(content);
        xmlFree(content);
    }
    return trimmed(text);
}

std::string
node_name(xmlNodePtr node)
{
    return reinterpret_cast<const char *>(node->name);
}

bool
has_element_child(xmlNodePtr node)
{
    for (xmlNodePtr c = node->children; c != nullptr; c = c->next) {
        if (c->type == XML_ELEMENT_NODE) {
            return true;
        }
    }
    return false;
}

std::vector<std::string>
split_bars(const std::string &line)
{
    std::vector<std::string> out;
    std::size_t from = 0;
    while (true) {
        const std::size_t bar = line.find('|', from);
        if (bar == std::string::npos) {
            out.push_back(trimmed(line.substr(from)));
            break;
        }
        out.push_back(trimmed(line.substr(from, bar - from)));
        from = bar + 1;
    }
    return out;
}

// A line of column names: every token starts with a lower-case letter.
bool
is_keyword_record(const std::vector<std::string> &tokens)
{
    for (const std::string &t : tokens) {
        if (t.empty() || t[0] < 'a' || t[0] > 'z') {
            return false;
        }
    }
    return !tokens.empty();
}

}  // namespace

const std::string *
Ades_group::child(const std::string &wanted) const
{
    for (const auto &c : children) {
        if (c.first == wanted) {
            return &c.second;
        }
    }
    return nullptr;
}

const std::string *
Ades_record::find(const std::string &wanted) const
{
    for (const auto &f : fields) {
        if (f.first == wanted) {
            return &f.second;
        }
    }
    return nullptr;
}

std::string
Ades_record::get(const std::string &wanted) const
{
    const std::string *value = find(wanted);
    return value == nullptr ? std::string() : *value;
}

const Ades_group *
Ades_block::group(const std::string &wanted) const
{
    for (const Ades_group &g : context) {
        if (g.name == wanted) {
            return &g;
        }
    }
    return nullptr;
}

const std::vector<std::string> &
ades_optical_order()
{
    // OpticalType in submit.xsd, with its groups written out: the
    // identification group, the location group, the photometry group.
    static const std::vector<std::string> order = {"permID", "provID",
        "artSat", "trkSub", "obsSubID", "mode", "stn", "sys", "ctr", "pos1",
        "pos2", "pos3", "posCov11", "posCov12", "posCov13", "posCov22",
        "posCov23", "posCov33", "obsTime", "rmsTime", "ra", "dec", "rmsRA",
        "rmsDec", "rmsCorr", "astCat", "mag", "rmsMag", "band", "fltr",
        "photCat", "photAp", "logSNR", "seeing", "exp", "rmsFit", "nStars",
        "disc", "uncTime", "notes", "remarks"};
    return order;
}

std::string
write_ades_xml(const Ades_file &file)
{
    std::string out = "<?xml version='1.0' encoding='UTF-8'?>\n";
    out += "<ades version=\"" + xml_escaped(file.version) + "\">\n";
    for (const Ades_block &block : file.blocks) {
        open_tag(out, 1, "obsBlock");
        open_tag(out, 2, "obsContext");
        for (const Ades_group &group : block.context) {
            if (group.children.empty()) {
                element(out, 3, group.name, group.value);
                continue;
            }
            open_tag(out, 3, group.name);
            for (const auto &child : group.children) {
                element(out, 4, child.first, child.second);
            }
            close_tag(out, 3, group.name);
        }
        close_tag(out, 2, "obsContext");
        open_tag(out, 2, "obsData");
        for (const Ades_record &record : block.records) {
            open_tag(out, 3, block.kind);
            for (const auto &field : record.fields) {
                element(out, 4, field.first, field.second);
            }
            close_tag(out, 3, block.kind);
        }
        close_tag(out, 2, "obsData");
        close_tag(out, 1, "obsBlock");
    }
    out += "</ades>\n";
    return out;
}

std::string
write_ades_psv(const Ades_file &file)
{
    std::string out = "# version=" + file.version + "\n";
    for (const Ades_block &block : file.blocks) {
        for (const Ades_group &group : block.context) {
            out += "# " + group.name;
            if (group.children.empty() && !group.value.empty()) {
                out += " " + group.value;
            }
            out += "\n";
            for (const auto &child : group.children) {
                out += "! " + child.first + " " + child.second + "\n";
            }
        }
        // The columns: every field some record has. Known fields in the
        // schema's order, then the rest as met.
        std::vector<std::string> columns;
        for (const Ades_record &record : block.records) {
            for (const auto &field : record.fields) {
                if (std::find(columns.begin(), columns.end(), field.first) ==
                    columns.end()) {
                    columns.push_back(field.first);
                }
            }
        }
        std::stable_sort(columns.begin(), columns.end(),
            [](const std::string &a, const std::string &b) {
                const int ia = order_of(a);
                const int ib = order_of(b);
                if (ia < 0 || ib < 0) {
                    return ia >= 0 && ib < 0;
                }
                return ia < ib;
            });
        std::vector<std::size_t> width(columns.size());
        for (std::size_t c = 0; c < columns.size(); ++c) {
            width[c] = columns[c].size();
            for (const Ades_record &record : block.records) {
                width[c] = std::max(width[c],
                    record.get(columns[c]).size());
            }
        }
        const auto line = [&](const std::vector<std::string> &cells) {
            for (std::size_t c = 0; c < cells.size(); ++c) {
                if (c > 0) {
                    out += '|';
                }
                out += cells[c];
                // The last column is not padded: it may be free words.
                if (c + 1 < cells.size()) {
                    out.append(width[c] - cells[c].size(), ' ');
                }
            }
            out += '\n';
        };
        line(columns);
        std::vector<std::string> cells(columns.size());
        for (const Ades_record &record : block.records) {
            for (std::size_t c = 0; c < columns.size(); ++c) {
                cells[c] = record.get(columns[c]);
            }
            line(cells);
        }
    }
    return out;
}

Ades_file
read_ades_xml(const std::string &text)
{
    xmlDocPtr doc = xmlReadMemory(text.data(),
        static_cast<int>(text.size()), "ades.xml", nullptr,
        XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
    if (doc == nullptr) {
        throw std::runtime_error("not well-formed XML");
    }
    Ades_file file;
    try {
        xmlNodePtr root = xmlDocGetRootElement(doc);
        if (root == nullptr || node_name(root) != "ades") {
            throw std::runtime_error("the root element is not 'ades'");
        }
        xmlChar *version = xmlGetProp(root,
            reinterpret_cast<const xmlChar *>("version"));
        file.version.clear();
        if (version != nullptr) {
            file.version = reinterpret_cast<const char *>(version);
            xmlFree(version);
        }
        for (xmlNodePtr b = root->children; b != nullptr; b = b->next) {
            if (b->type != XML_ELEMENT_NODE) {
                continue;
            }
            if (node_name(b) != "obsBlock") {
                throw std::runtime_error("'" + node_name(b) + "' where "
                    "only obsBlock may stand");
            }
            Ades_block block;
            block.kind.clear();
            for (xmlNodePtr part = b->children; part != nullptr;
                part = part->next) {
                if (part->type != XML_ELEMENT_NODE) {
                    continue;
                }
                if (node_name(part) == "obsContext") {
                    for (xmlNodePtr g = part->children; g != nullptr;
                        g = g->next) {
                        if (g->type != XML_ELEMENT_NODE) {
                            continue;
                        }
                        Ades_group group;
                        group.name = node_name(g);
                        if (!has_element_child(g)) {
                            group.value = node_text(g);
                        }
                        for (xmlNodePtr c = g->children; c != nullptr;
                            c = c->next) {
                            if (c->type == XML_ELEMENT_NODE) {
                                group.children.emplace_back(node_name(c),
                                    node_text(c));
                            }
                        }
                        block.context.push_back(std::move(group));
                    }
                } else if (node_name(part) == "obsData") {
                    for (xmlNodePtr r = part->children; r != nullptr;
                        r = r->next) {
                        if (r->type != XML_ELEMENT_NODE) {
                            continue;
                        }
                        if (block.kind.empty()) {
                            block.kind = node_name(r);
                        } else if (block.kind != node_name(r)) {
                            throw std::runtime_error("a block holds both '" +
                                block.kind + "' and '" + node_name(r) +
                                "' observations");
                        }
                        Ades_record record;
                        for (xmlNodePtr f = r->children; f != nullptr;
                            f = f->next) {
                            if (f->type == XML_ELEMENT_NODE) {
                                record.fields.emplace_back(node_name(f),
                                    node_text(f));
                            }
                        }
                        block.records.push_back(std::move(record));
                    }
                } else {
                    throw std::runtime_error("'" + node_name(part) +
                        "' inside an obsBlock");
                }
            }
            if (block.kind.empty()) {
                block.kind = "optical";
            }
            file.blocks.push_back(std::move(block));
        }
    } catch (...) {
        xmlFreeDoc(doc);
        throw;
    }
    xmlFreeDoc(doc);
    return file;
}

Ades_file
read_ades_psv(const std::string &text)
{
    Ades_file file;
    file.version.clear();
    std::istringstream in(text);
    std::string raw;
    long number = 0;
    std::vector<std::string> columns;
    bool in_header = false;
    const auto fail = [&](const std::string &why) {
        throw std::runtime_error("line " + std::to_string(number) + ": " +
            why);
    };
    while (std::getline(in, raw)) {
        ++number;
        if (!raw.empty() && raw.back() == '\r') {
            raw.pop_back();
        }
        if (trimmed(raw).empty()) {
            continue;
        }
        if (number == 1 || file.version.empty()) {
            const std::string line = trimmed(raw);
            const std::string lead = "# version=";
            if (line.compare(0, lead.size(), lead) != 0) {
                fail("the first line must be '# version=...'");
            }
            file.version = trimmed(line.substr(lead.size()));
            continue;
        }
        if (raw[0] == '#') {
            const std::string rest = trimmed(raw.substr(1));
            const std::size_t space = rest.find(' ');
            Ades_group group;
            group.name = rest.substr(0, space);
            if (space != std::string::npos) {
                group.value = trimmed(rest.substr(space + 1));
            }
            if (group.name.empty()) {
                fail("a '#' line with no element name");
            }
            // A header after data lines, or the first of all, starts a
            // block.
            if (!in_header) {
                file.blocks.emplace_back();
                columns.clear();
                in_header = true;
            }
            file.blocks.back().context.push_back(std::move(group));
            continue;
        }
        if (raw[0] == '!') {
            if (!in_header || file.blocks.back().context.empty()) {
                fail("a '!' line with no '#' line before it");
            }
            const std::string rest = trimmed(raw.substr(1));
            const std::size_t space = rest.find(' ');
            if (space == std::string::npos) {
                fail("a '!' line with a name and no value");
            }
            file.blocks.back().context.back().children.emplace_back(
                rest.substr(0, space), trimmed(rest.substr(space + 1)));
            continue;
        }
        if (file.blocks.empty()) {
            fail("observations before any header");
        }
        const std::vector<std::string> tokens = split_bars(raw);
        if (is_keyword_record(tokens)) {
            columns = tokens;
            in_header = false;
            continue;
        }
        if (columns.empty()) {
            fail("an observation with no line of column names before it");
        }
        if (tokens.size() != columns.size()) {
            fail("an observation with " + std::to_string(tokens.size()) +
                " fields under " + std::to_string(columns.size()) +
                " column names");
        }
        Ades_record record;
        for (std::size_t c = 0; c < columns.size(); ++c) {
            if (!tokens[c].empty()) {
                record.fields.emplace_back(columns[c], tokens[c]);
            }
        }
        file.blocks.back().records.push_back(std::move(record));
    }
    if (file.version.empty()) {
        throw std::runtime_error("no '# version=' line");
    }
    return file;
}

std::string
ades_time(Utc_time when, int decimals)
{
    if (decimals < 0 || decimals > 6) {
        throw std::invalid_argument("ades_time: 0 to 6 decimals");
    }
    return format_utc(when, decimals) + "Z";
}

int
ades_decimals(double sigma, int most)
{
    if (!(sigma > 0.0) || !std::isfinite(sigma)) {
        throw std::invalid_argument("ades_decimals: sigma must be above 0");
    }
    // A hair is taken off before rounding up, so that a sigma printed as
    // exactly 0.1 or 0.01 does not gain a digit from binary rounding.
    const int digits =
        static_cast<int>(std::ceil(1.0 - std::log10(sigma) - 1e-9));
    return std::max(0, std::min(most, digits));
}

std::string
ades_fixed(double value, int decimals)
{
    if (!std::isfinite(value)) {
        throw std::invalid_argument("ades_fixed: not a finite number");
    }
    char text[64];
    std::snprintf(text, sizeof(text), "%.*f", decimals, value);
    std::string out = text;
    // "-0.00" is 0.
    if (out[0] == '-' && out.find_first_not_of("-0.") == std::string::npos) {
        out.erase(0, 1);
    }
    return out;
}

std::string
ades_uncertainty(double value)
{
    if (!(value > 0.0) || !std::isfinite(value)) {
        throw std::invalid_argument(
            "ades_uncertainty: the value must be above 0");
    }
    // Round to 2 significant figures, then print with the decimals that
    // shows both. Rounding can carry (0.0996 to 0.10), so the exponent is
    // taken again from the rounded value.
    int exponent = static_cast<int>(std::floor(std::log10(value)));
    double step = std::pow(10.0, exponent - 1);
    const double rounded = std::round(value / step) * step;
    exponent = static_cast<int>(std::floor(std::log10(rounded) + 1e-9));
    return ades_fixed(rounded, std::max(0, 1 - exponent));
}

int
significant_figures(const std::string &text)
{
    std::string digits;
    bool point = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c >= '0' && c <= '9') {
            digits += c;
        } else if (c == '.' && !point) {
            point = true;
        } else if ((c == '+' || c == '-') && i == 0) {
            continue;
        } else {
            return 0;
        }
    }
    if (digits.empty()) {
        return 0;
    }
    const std::size_t first = digits.find_first_not_of('0');
    if (first == std::string::npos) {
        return 0;
    }
    digits.erase(0, first);
    if (!point) {
        const std::size_t last = digits.find_last_not_of('0');
        digits.erase(last + 1);
    }
    return static_cast<int>(digits.size());
}

int
decimals_of(const std::string &text)
{
    const std::size_t point = text.find('.');
    return point == std::string::npos ? 0 :
        static_cast<int>(text.size() - point - 1);
}

}  // namespace objectica
