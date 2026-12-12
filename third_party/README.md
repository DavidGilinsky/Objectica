<!--
  Author:        David Gilinsky
  File:          third_party/README.md
  Purpose:       What is vendored here, at which version, under which license.
  Created:       2026-12-10
  Last Modified: 2026-12-12
  Version:       0.2.0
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

# Submodules

2 C libraries that compute the precise positions of known objects are git
submodules, pinned by commit. After cloning, fetch them with

```sh
git submodule update --init
```

or configure with `-DOBJ_WITH_ASSIST=OFF` to build without them; Objectica
then still screens the orbit file and says that precise positions are not in
the build.

| Library | Folder | Pinned at | License |
|---|---|---|---|
| REBOUND | `rebound/` | tag `4.6.0`, commit `e3b07aa88dc4b004d82c03da070a89de5b699a2c` | GPL-3.0-or-later |
| ASSIST | `assist/` | commit `69e003ea075511dfdeb122c7c87787296ba08e88`, whose `version.txt` reads 1.2.0 | GPL-3.0-or-later |

ASSIST is pinned by commit and not by tag because its tags `v1.2.0`, `v1.2.1`
and `v1.2.2` all name one commit whose `version.txt` reads 1.1.9. Their
upstream homes are https://github.com/hannorein/rebound and
https://github.com/matthewholman/assist.

Objectica's own CMake compiles the 2 libraries' C files, without REBOUND's
display, web server and MPI code and without this project's warning flags.
Their headers do not compile as C++, so `src/orbit/assist_shim.c` is the only
file that includes them. Nothing in either folder is changed.

To move a pin: check out the new commit in the folder, rebuild, and run
`assist_test` with `OBJ_TEST_JPL` naming the folder of JPL's files; its
limits are the accuracy measured with the versions above.
