/* ---------------------------------------------------------------------------
 * Author:        David Gilinsky
 * File:          assist_shim.c
 * Purpose:       Plain C functions over ASSIST and REBOUND. See
 *                assist_shim.h for units, axes, times and threads.
 *
 *                Built against REBOUND 4.6.0 and ASSIST commit 69e003e
 *                (version 1.2.0), both pinned as submodules under
 *                third_party/. Measured on 2026-12-11 with these versions
 *                and JPL's de440.bsp and sb441-n16.bsp: the Earth within
 *                0.03 m of JPL Horizons at 4 dates; (433) Eros carried 194
 *                days from Horizons' own state lands 2.0 m from Horizons'
 *                state there.
 * Created:       2026-12-12
 * Last Modified: 2026-12-14
 * Version:       0.1.0
 * License:       GPL-3.0-or-later
 * ------------------------------------------------------------------------ */

#include "assist_shim.h"

#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rebound.h"
#include "assist.h"

struct obj_ephem {
    struct assist_ephem *assist;
};

static pthread_mutex_t integrate_lock = PTHREAD_MUTEX_INITIALIZER;

/*
 * Write text, or "name: text" when name is given, into error. Does nothing
 * when error is NULL or has no room.
 */
static void
set_error(char *error, size_t error_size, const char *text, const char *name)
{
    if (error == NULL || error_size == 0) {
        return;
    }
    if (name != NULL) {
        snprintf(error, error_size, "%s: %s", name, text);
    } else {
        snprintf(error, error_size, "%s", text);
    }
}

/*
 * An SPK kernel is a DAF file whose first 8 bytes read "DAF/SPK ". ASSIST
 * also reads JPL's older binary files; Objectica fetches and checks only
 * the kernels, so anything else is refused here with a reason.
 */
static int
looks_like_spk(const char *path, char *error, size_t error_size)
{
    FILE *in = fopen(path, "rb");
    if (in == NULL) {
        set_error(error, error_size, "cannot be opened", path);
        return 0;
    }
    char head[8];
    const size_t got = fread(head, 1, sizeof head, in);
    fclose(in);
    if (got != sizeof head || memcmp(head, "DAF/SPK", 7) != 0) {
        set_error(error, error_size, "is not an SPK kernel", path);
        return 0;
    }
    return 1;
}

/*
 * Check both files, hand them to ASSIST, and confirm ASSIST counts time from
 * J2000.0. NULL with the reason in error on any failure.
 */
struct obj_ephem *
obj_ephem_open(const char *planets_path, const char *asteroids_path,
    char *error, size_t error_size)
{
    if (planets_path == NULL || asteroids_path == NULL) {
        set_error(error, error_size, "both files must be named", NULL);
        return NULL;
    }
    if (!looks_like_spk(planets_path, error, error_size) ||
        !looks_like_spk(asteroids_path, error, error_size)) {
        return NULL;
    }
    struct obj_ephem *ephem = calloc(1, sizeof *ephem);
    if (ephem == NULL) {
        set_error(error, error_size, "out of memory", NULL);
        return NULL;
    }
    /* ASSIST takes the names as char *, and does not write to them. */
    char *planets = strdup(planets_path);
    char *asteroids = strdup(asteroids_path);
    if (planets != NULL && asteroids != NULL) {
        ephem->assist = assist_ephem_create(planets, asteroids);
    }
    free(planets);
    free(asteroids);
    if (ephem->assist == NULL) {
        set_error(error, error_size,
            "ASSIST could not read JPL's files (its own message is on the "
            "standard error stream)", NULL);
        free(ephem);
        return NULL;
    }
    if (ephem->assist->jd_ref != OBJ_EPHEM_EPOCH_JD) {
        set_error(error, error_size,
            "ASSIST counts time from an epoch other than J2000.0", NULL);
        obj_ephem_close(ephem);
        return NULL;
    }
    return ephem;
}

/* Free ASSIST's tables and the handle. NULL is allowed. */
void
obj_ephem_close(struct obj_ephem *ephem)
{
    if (ephem == NULL) {
        return;
    }
    if (ephem->assist != NULL) {
        assist_ephem_free(ephem->assist);
    }
    free(ephem);
}

/* The first and last times ASSIST reports for the files. */
void
obj_ephem_coverage(const struct obj_ephem *ephem, double *first, double *last)
{
    assist_ephem_time_bounds(ephem->assist, first, last);
}

/* The versions of REBOUND and ASSIST compiled in, as static text. */
const char *
obj_ephem_versions(void)
{
    /* Every call writes the same bytes, so 2 threads cannot disagree. */
    static char text[96];
    snprintf(text, sizeof text, "REBOUND %s, ASSIST %s", reb_version_str,
        assist_version_str);
    return text;
}

/*
 * The state of the Sun, the Earth or the Moon at t. Returns 1 for any other
 * body, a time outside the files, or a failure in ASSIST.
 */
int
obj_ephem_body(const struct obj_ephem *ephem, int body, double t,
    double state[6])
{
    int assist_body;
    if (body == OBJ_EPHEM_SUN) {
        assist_body = ASSIST_BODY_SUN;
    } else if (body == OBJ_EPHEM_EARTH) {
        assist_body = ASSIST_BODY_EARTH;
    } else if (body == OBJ_EPHEM_MOON) {
        assist_body = ASSIST_BODY_MOON;
    } else {
        return 1;
    }
    /*
     * ASSIST reads past its tables for a time far outside them (a crash,
     * seen at 1e7 days), so the span is checked here first.
     */
    double first = 0.0;
    double last = 0.0;
    assist_ephem_time_bounds(ephem->assist, &first, &last);
    if (!(t >= first && t <= last)) {
        return 1;
    }
    int flag = 0;
    const struct reb_particle p =
        assist_get_particle_with_error(ephem->assist, assist_body, t, &flag);
    if (flag != ASSIST_SUCCESS) {
        return 1;
    }
    state[0] = p.x;
    state[1] = p.y;
    state[2] = p.z;
    state[3] = p.vx;
    state[4] = p.vy;
    state[5] = p.vz;
    return 0;
}

/*
 * Integrate 1 massless body from state0 at t0 to each time in turn, under the
 * lock, with a new simulation each call. Returns 1 with the reason in error
 * when a time is outside the files or the integration fails.
 */
int
obj_ephem_propagate(struct obj_ephem *ephem, double t0,
    const double state0[6], size_t count, const double *times,
    double (*states)[6], char *error, size_t error_size)
{
    double first = 0.0;
    double last = 0.0;
    assist_ephem_time_bounds(ephem->assist, &first, &last);
    if (!(t0 >= first && t0 <= last)) {
        set_error(error, error_size,
            "the starting time is outside JPL's files", NULL);
        return 1;
    }
    for (size_t i = 0; i < count; ++i) {
        if (!(times[i] >= first && times[i] <= last)) {
            set_error(error, error_size,
                "a time asked for is outside JPL's files", NULL);
            return 1;
        }
    }

    pthread_mutex_lock(&integrate_lock);
    /* REBOUND installs its own SIGINT handler on every integration. */
    struct sigaction before;
    const int have_before = sigaction(SIGINT, NULL, &before) == 0;

    int failed = 0;
    struct reb_simulation *sim = reb_simulation_create();
    struct assist_extras *extras = NULL;
    if (sim == NULL) {
        set_error(error, error_size, "out of memory", NULL);
        failed = 1;
    } else {
        sim->t = t0;
        extras = assist_attach(sim, ephem->assist);
        if (extras == NULL) {
            set_error(error, error_size, "ASSIST would not attach", NULL);
            failed = 1;
        }
    }
    if (!failed) {
        struct reb_particle p = {0};
        p.x = state0[0];
        p.y = state0[1];
        p.z = state0[2];
        p.vx = state0[3];
        p.vy = state0[4];
        p.vz = state0[5];
        reb_simulation_add(sim, p);
        for (size_t i = 0; i < count && !failed; ++i) {
            if (times[i] != sim->t) {
                const enum REB_STATUS status =
                    reb_simulation_integrate(sim, times[i]);
                if (status != REB_STATUS_SUCCESS) {
                    char text[80];
                    snprintf(text, sizeof text,
                        "the integration stopped with REBOUND status %d",
                        (int)status);
                    set_error(error, error_size, text, NULL);
                    failed = 1;
                    break;
                }
            }
            const struct reb_particle *q = &sim->particles[0];
            states[i][0] = q->x;
            states[i][1] = q->y;
            states[i][2] = q->z;
            states[i][3] = q->vx;
            states[i][4] = q->vy;
            states[i][5] = q->vz;
        }
    }
    if (extras != NULL) {
        assist_free(extras);
    }
    if (sim != NULL) {
        reb_simulation_free(sim);
    }
    if (have_before) {
        sigaction(SIGINT, &before, NULL);
    }
    pthread_mutex_unlock(&integrate_lock);
    return failed;
}
