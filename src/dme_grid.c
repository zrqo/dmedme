/*
 * Copyright (c) 2026, Barry Martin
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifdef __linux__
#  ifndef _DEFAULT_SOURCE
#    define _DEFAULT_SOURCE
#  endif
#  ifndef _POSIX_C_SOURCE
#    define _POSIX_C_SOURCE 200809L
#  endif
#endif

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "geodesic.h"

#define DEG2RAD 0.0174532925199432957692
#define NM_TO_M 1852.0
#define EARTH_MIN_R_M 6335439.0 /* smallest meridional radius for safe bound */
#define WGS84_A 6378137.0
#define WGS84_F (1.0 / 298.257223563)

typedef struct {
    double lat;
    double lon;
    double ux, uy, uz;
    double max_range_m;
    double cos_bound;
} station_t;

typedef struct {
    const station_t *stations;
    int n_stations;
    int ncols;
    int nrows;
    double lat_min;
    double lon_min;
    double step_deg;
    double min_range_m;
    float *grid;
    int row_start;
    int row_end;
} work_t;

static void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s [options] [-f dmes.tsv]\n"
        "  -a <alt_ft>    Aircraft altitude in ft (default: 10000)\n"
        "  -s <step_deg>  Grid resolution in degrees (default: 0.05)\n"
        "  -b <bbox>      latmin,lonmin,latmax,lonmax (default: 34,-12,72,35)\n"
        "  -c <cap_nm>    Max DME range cap in NM, 0=none (default: 200)\n"
        "  -l <low_nm>    Cap for LOW/TERMINAL DMEs in NM, 0=same as -c (default: 0)\n"
        "  -m <min_nm>    Min range from DME in NM (default: 0)\n"
        "  -k <factor>    LOS factor k*(sqrt(h1)+sqrt(h2)) (default: 1.23)\n"
        "  -j <threads>   Worker threads (default: auto)\n"
        "  -f <file>      Input TSV file (default: stdin)\n",
        prog);
}

static void *worker_fn(void *arg) {
    work_t *w = (work_t *)arg;
    struct geod_geodesic g;
    geod_init(&g, WGS84_A, WGS84_F);

    int azi_cap = 256;
    double *azi = malloc((size_t)azi_cap * sizeof(double));
    if (!azi) {
        fprintf(stderr, "Out of memory in worker thread\n");
        return NULL;
    }

    for (int r = w->row_start; r < w->row_end; r++) {
        /* ESRI ASCII row 0 is northernmost */
        double lat = w->lat_min + (double)(w->nrows - 1 - r) * w->step_deg;
        double clat = cos(lat * DEG2RAD);
        double slat = sin(lat * DEG2RAD);

        for (int c = 0; c < w->ncols; c++) {
            double lon = w->lon_min + (double)c * w->step_deg;
            double ux = clat * cos(lon * DEG2RAD);
            double uy = clat * sin(lon * DEG2RAD);
            double uz = slat;

            int n_vis = 0;
            for (int i = 0; i < w->n_stations; i++) {
                const station_t *st = &w->stations[i];
                double dot = ux * st->ux + uy * st->uy + uz * st->uz;
                if (dot < st->cos_bound) continue;

                double s12, azi1, azi2;
                geod_inverse(&g, lat, lon, st->lat, st->lon, &s12, &azi1, &azi2);
                if (s12 <= st->max_range_m && s12 >= w->min_range_m) {
                    if (n_vis == azi_cap) {
                        azi_cap *= 2;
                        double *tmp = realloc(azi, (size_t)azi_cap * sizeof(double));
                        if (!tmp) {
                            free(azi);
                            return NULL;
                        }
                        azi = tmp;
                    }
                    azi[n_vis++] = azi1;
                }
            }

            float val;
            if (n_vis < 2) {
                val = -1.0f;
            } else {
                double best = 0.0;
                for (int i = 0; i < n_vis; i++) {
                    for (int j = i + 1; j < n_vis; j++) {
                        double d = fabs(azi[i] - azi[j]);
                        if (d > 180.0) d = 360.0 - d;
                        if (d > 90.0)  d = 180.0 - d;
                        if (d > best)  best = d;
                    }
                }
                val = (float)best;
            }
            w->grid[(size_t)r * (size_t)w->ncols + (size_t)c] = val;
        }
    }

    free(azi);
    return NULL;
}

int main(int argc, char **argv) {
    double alt_ft = 10000.0;
    double step_deg = 0.05;
    double lat_min = 34.0, lon_min = -12.0, lat_max = 72.0, lon_max = 35.0;
    double cap_nm = 200.0;
    double low_cap_nm = 0.0;
    double min_nm = 0.0;
    double los_k = 1.23;
    int n_threads = 0;
    const char *infile = NULL;
    int opt;

    while ((opt = getopt(argc, argv, "a:s:b:c:l:m:k:j:f:h")) != -1) {
        switch (opt) {
        case 'a': alt_ft = atof(optarg); break;
        case 's': step_deg = atof(optarg); break;
        case 'b':
            if (sscanf(optarg, "%lf,%lf,%lf,%lf", &lat_min, &lon_min, &lat_max, &lon_max) != 4) {
                fprintf(stderr, "Invalid bbox\n");
                return 1;
            }
            break;
        case 'c': cap_nm = atof(optarg); break;
        case 'l': low_cap_nm = atof(optarg); break;
        case 'm': min_nm = atof(optarg); break;
        case 'k': los_k = atof(optarg); break;
        case 'j': n_threads = atoi(optarg); break;
        case 'f': infile = optarg; break;
        case 'h':
        default:
            usage(argv[0]);
            return (opt == 'h') ? 0 : 1;
        }
    }

    if (step_deg <= 0.0 || alt_ft < 0.0 || lat_max <= lat_min || lon_max <= lon_min) {
        fprintf(stderr, "Invalid parameters\n");
        return 1;
    }

if (n_threads <= 0) {
#ifdef _SC_NPROCESSORS_ONLN
        long cpus = sysconf(_SC_NPROCESSORS_ONLN);
        n_threads = (cpus > 0) ? (int)cpus : 1;
#else
        n_threads = 1;
#endif
    }

    FILE *fp = stdin;
    if (infile) {
        fp = fopen(infile, "r");
        if (!fp) {
            perror(infile);
            return 1;
        }
    }

    int cap = 1024;
    int n_stations = 0;
    station_t *stations = malloc((size_t)cap * sizeof(station_t));
    if (!stations) {
        fprintf(stderr, "Out of memory\n");
        return 1;
    }

    double sqrt_alt = sqrt(alt_ft);
    char line[1024];
    while (fgets(line, sizeof(line), fp)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;

        char ident[64], usage_s[64], power_s[64], type_s[64];
        double lat, lon, elev;
        if (sscanf(line, "%63s %lf %lf %lf %63s %63s %63s",
                   ident, &lat, &lon, &elev, usage_s, power_s, type_s) != 7) {
            continue;
        }

        double h_tx = (elev > 0.0) ? elev : 0.0;
        double r_nm = los_k * (sqrt(h_tx) + sqrt_alt);
        double st_cap = cap_nm;
        if (low_cap_nm > 0.0 &&
            (strcasecmp(power_s, "LOW") == 0 || strcasecmp(usage_s, "TERMINAL") == 0)) {
            st_cap = (st_cap > 0.0 && st_cap < low_cap_nm) ? st_cap : low_cap_nm;
        }
        if (st_cap > 0.0 && r_nm > st_cap) r_nm = st_cap;

        double r_m = r_nm * NM_TO_M;
        double ang = (r_m / EARTH_MIN_R_M) + 0.025; /* safe ~1.4 deg margin */
        double cos_b = (ang >= 3.14159265) ? -2.0 : cos(ang);

        if (n_stations == cap) {
            cap *= 2;
            station_t *tmp = realloc(stations, (size_t)cap * sizeof(station_t));
            if (!tmp) {
                fprintf(stderr, "Out of memory\n");
                free(stations);
                return 1;
            }
            stations = tmp;
        }

        station_t *st = &stations[n_stations++];
        st->lat = lat;
        st->lon = lon;
        st->ux = cos(lat * DEG2RAD) * cos(lon * DEG2RAD);
        st->uy = cos(lat * DEG2RAD) * sin(lon * DEG2RAD);
        st->uz = sin(lat * DEG2RAD);
        st->max_range_m = r_m;
        st->cos_bound = cos_b;
    }
    if (infile) fclose(fp);

    int ncols = (int)floor((lon_max - lon_min) / step_deg + 0.5) + 1;
    int nrows = (int)floor((lat_max - lat_min) / step_deg + 0.5) + 1;
    float *grid = malloc((size_t)nrows * (size_t)ncols * sizeof(float));
    if (!grid) {
        fprintf(stderr, "Out of memory allocating %d x %d grid\n", ncols, nrows);
        free(stations);
        return 1;
    }

    if (n_threads > nrows) n_threads = nrows;
    fprintf(stderr, "Loaded %d stations; computing %d x %d grid at %.0f ft using %d thread(s)...\n",
            n_stations, ncols, nrows, alt_ft, n_threads);

    pthread_t *tids = malloc((size_t)n_threads * sizeof(pthread_t));
    work_t *works = malloc((size_t)n_threads * sizeof(work_t));
    if (!tids || !works) {
        fprintf(stderr, "Out of memory\n");
        return 1;
    }

    for (int t = 0; t < n_threads; t++) {
        works[t].stations = stations;
        works[t].n_stations = n_stations;
        works[t].ncols = ncols;
        works[t].nrows = nrows;
        works[t].lat_min = lat_min;
        works[t].lon_min = lon_min;
        works[t].step_deg = step_deg;
        works[t].min_range_m = min_nm * NM_TO_M;
        works[t].grid = grid;
        works[t].row_start = (t * nrows) / n_threads;
        works[t].row_end = ((t + 1) * nrows) / n_threads;
        pthread_create(&tids[t], NULL, worker_fn, &works[t]);
    }
    for (int t = 0; t < n_threads; t++) {
        pthread_join(tids[t], NULL);
    }

    /* Emit ESRI ASCII Grid */
    printf("ncols         %d\n", ncols);
    printf("nrows         %d\n", nrows);
    printf("xllcenter     %.6f\n", lon_min);
    printf("yllcenter     %.6f\n", lat_min);
    printf("cellsize      %.6f\n", step_deg);
    printf("NODATA_value  -9999\n");

    for (int r = 0; r < nrows; r++) {
        for (int c = 0; c < ncols; c++) {
            float v = grid[(size_t)r * (size_t)ncols + (size_t)c];
            if (c > 0) putchar(' ');
            printf("%.2f", v);
        }
        putchar('\n');
    }

    free(tids);
    free(works);
    free(grid);
    free(stations);
    return 0;
}
