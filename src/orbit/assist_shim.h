/* ---------------------------------------------------------------------------
 * Author:        David Gilinsky
 * File:          assist_shim.h
 * Purpose:       The only doorway to ASSIST and REBOUND. Their headers do not
 *                compile as C++, so assist_shim.c includes them and offers
 *                the plain C functions below; nothing else in Objectica sees
 *                either library.
 *
 *                Units and axes, for every function here: positions in au
 *                and velocities in au per day, from the solar system
 *                barycenter, in the ICRF axes of JPL's files. Times are days
 *                of Barycentric Dynamical Time (TDB) counted from J2000.0,
 *                that is JD(TDB) - 2451545.0, as 1 double: at 10000 days a
 *                double resolves 2e-12 day, which is 0.16 microsecond.
 *
 *                Threads: ASSIST's caches and REBOUND's signal handling are
 *                not known to be safe with several integrations at once, so
 *                obj_ephem_propagate() holds 1 lock for the whole process.
 *                Integrating replaces the program's SIGINT handler; the
 *                handler found on entry is put back before returning.
 * Created:       2026-12-12
 * Last Modified: 2026-12-14
 * Version:       0.1.0
 * License:       GPL-3.0-or-later
 * ------------------------------------------------------------------------ */

#ifndef OBJ_ASSIST_SHIM_H
#define OBJ_ASSIST_SHIM_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* JD(TDB) of the zero of every time below. */
#define OBJ_EPHEM_EPOCH_JD 2451545.0

/* The bodies obj_ephem_body() knows, numbered as ASSIST numbers them. */
#define OBJ_EPHEM_SUN 0
#define OBJ_EPHEM_EARTH 3
#define OBJ_EPHEM_MOON 4

struct obj_ephem;

/*
 * Open JPL's planetary file (de440.bsp) and its file of 16 massive
 * asteroids (sb441-n16.bsp). Returns NULL on failure, with the reason in
 * error. A file that does not begin with the letters of an SPK kernel is
 * refused before ASSIST sees it.
 */
struct obj_ephem *obj_ephem_open(const char *planets_path,
    const char *asteroids_path, char *error, size_t error_size);

/* Free what obj_ephem_open() returned. NULL is allowed. */
void obj_ephem_close(struct obj_ephem *ephem);

/* The span of time both files cover, in days from J2000.0 TDB. */
void obj_ephem_coverage(const struct obj_ephem *ephem, double *first,
    double *last);

/* "REBOUND 4.6.0, ASSIST 1.2.0": the versions compiled in. */
const char *obj_ephem_versions(void);

/*
 * The state of a body from the files: state[0..2] position, state[3..5]
 * velocity. Returns 0 on success, nonzero when the time is outside the
 * files or the body is not one of those above.
 */
int obj_ephem_body(const struct obj_ephem *ephem, int body, double t,
    double state[6]);

/*
 * Carry a massless body from its state at t0 to each of the times given, in
 * the order given, under the Sun, the planets, the Moon, Pluto and the 16
 * asteroids, with relativity and the Earth's and Sun's flattening (ASSIST's
 * default forces, no non-gravitational term). Times may run forward or
 * back. Fills states[i][0..5] for each time. Returns 0 on success; on
 * failure nonzero, with the reason in error and the states not to be used.
 */
int obj_ephem_propagate(struct obj_ephem *ephem, double t0,
    const double state0[6], size_t count, const double *times,
    double (*states)[6], char *error, size_t error_size);

#ifdef __cplusplus
}
#endif

#endif /* OBJ_ASSIST_SHIM_H */
