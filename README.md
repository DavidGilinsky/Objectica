<!--
  Author:        David Gilinsky
  File:          README.md
  Purpose:       Project overview and current status.
  Created:       2026-12-10
  Last Modified: 2026-12-10
  Version:       0.0.1
  License:       GPL-3.0-or-later
-->

# Objectica

A Linux pipeline that finds and measures solar system objects (asteroids,
comets, near-Earth objects) in a set of image frames, and reports the
measurements in the form the [Minor Planet Center](https://minorplanetcenter.net/)
accepts.

The goals:

- Cover the functionality of the Windows package Astrometrica: plate solving
  against a reference catalog, photometry, moving object detection, track and
  stack, known object identification, and MPC report generation.
- Run unattended, from frames arriving on disk through to a report ready for
  review.
- Use every core available, and a GPU when one is present, with a CPU path that
  gives the same results when one is not.
- Fit alongside the [NightWatcher2](https://github.com/DavidGilinsky/NightWatcher2)
  collection of observatory tools.

## Status

Research and planning. There is no code yet. The MPC requirements and the
Astrometrica feature set are being documented first; the architecture
description follows from those.

## Language and build

C++17 and CMake, on Linux.

## License

[GPL-3.0-or-later](LICENSE).
