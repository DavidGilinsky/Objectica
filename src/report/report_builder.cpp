// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/report/report_builder.cpp
// Purpose:       From measured positions to a report with the verdict of
//                both layers of checking.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "report_builder.hpp"

#include <stdexcept>

namespace objectica {

// The schema's refusals plus the findings that are errors.
long
Checked_report::errors() const
{
    long count = static_cast<long>(schema_errors.size());
    for (const Ades_finding &f : findings) {
        count += f.error ? 1 : 0;
    }
    return count;
}

// Valid means checked by the schema and free of errors.
bool
Checked_report::valid() const
{
    return schema_checked && errors() == 0;
}

// Chooses, builds, writes both forms, and runs both layers of checking.
Checked_report
make_report(std::vector<Report_position> positions,
    const Observatory &observatory, const Report_options &options,
    bool application, const Ades_values &values,
    const std::string &schema_path, const std::string &software)
{
    Checked_report out;
    out.application = application;
    out.chosen = select_positions(std::move(positions), options);
    if (out.chosen.kept.empty()) {
        throw std::runtime_error("no position is left to report");
    }
    out.file = build_ades(out.chosen.kept, observatory, options,
        application, software);
    out.xml = write_ades_xml(out.file);
    out.psv = write_ades_psv(out.file);
    // The PSV is checked as the MPC checks it: read back and turned into
    // XML.
    if (write_ades_xml(read_ades_psv(out.psv)) != out.xml) {
        throw std::runtime_error("the PSV does not read back as the same "
            "report as the XML; this is a fault in Objectica");
    }
    if (!schema_path.empty()) {
        out.schema_errors = check_ades_schema(out.xml, schema_path);
        out.schema_checked = true;
    }
    out.findings = check_ades_rules(out.file, values);
    if (application) {
        const std::vector<Ades_finding> extra =
            check_application(out.file, out.chosen.kept, &out.progress);
        out.findings.insert(out.findings.end(), extra.begin(), extra.end());
    }
    return out;
}

}  // namespace objectica
