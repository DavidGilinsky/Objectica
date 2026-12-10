<!--
  Author:        David Gilinsky
  File:          third_party/README.md
  Purpose:       What is vendored here, at which version, under which license.
  Created:       2026-12-10
  Last Modified: 2026-12-10
  Version:       0.1.0
  License:       GPL-3.0-or-later
-->

# Vendored libraries

Single-header libraries copied in unmodified, so a build needs no network.
Each file carries its own copyright and license notice at the top. Versions
are checked by `tests/third_party_test.cpp`.

| Library | File | Version | License | sha256 of the file |
|---|---|---|---|---|
| cpp-httplib | `httplib/httplib.h` | 0.15.3 | MIT | `a3347656c71c81c3fe510fdb1ff229d7db52eb7df04d3342d340eba0b6ad50ea` |
| nlohmann/json | `nlohmann/json.hpp` | 3.11.3 | MIT | `9bea4c8066ef4a1c206b2be5a36302f8926f7fdc6087af5d20b417d0cf103ea6` |

Both were copied on 2026-12-10 from the StarBase repository's `third_party/`
directory, which holds the same versions. Their upstream homes are
https://github.com/yhirose/cpp-httplib and https://github.com/nlohmann/json.

To update one: replace the file with the upstream release, update this table
and the version checks in the test, and build.
