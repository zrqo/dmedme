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

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define MAX_COLS  64
#define MAX_FLEN  512

typedef struct {
    int ident;
    int type;
    int lat;
    int lon;
    int elev;
    int dme_lat;
    int dme_lon;
    int dme_elev;
    int dme_freq;
    int dme_chan;
    int usage;
    int power;
} col_map_t;

static void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s [-f navaids.csv] [-b latmin,lonmin,latmax,lonmax]\n"
        "Reads OurAirports navaids.csv and writes DME stations as TSV to stdout.\n",
        prog);
}

static int read_csv_record(FILE *fp, char fields[MAX_COLS][MAX_FLEN]) {
    int col = 0;
    int flen = 0;
    int in_quotes = 0;
    int c;

    fields[0][0] = '\0';

    while ((c = fgetc(fp)) != EOF) {
        if (in_quotes) {
            if (c == '"') {
                int next = fgetc(fp);
                if (next == '"') {
                    if (flen < MAX_FLEN - 1) fields[col][flen++] = '"';
                } else {
                    in_quotes = 0;
                    if (next != EOF) ungetc(next, fp);
                }
            } else {
                if (flen < MAX_FLEN - 1) fields[col][flen++] = (char)c;
            }
        } else {
            if (c == '"' && flen == 0) {
                in_quotes = 1;
            } else if (c == ',') {
                fields[col][flen] = '\0';
                if (col + 1 < MAX_COLS) {
                    col++;
                    flen = 0;
                    fields[col][0] = '\0';
                }
            } else if (c == '\r') {
                continue;
            } else if (c == '\n') {
                if (col == 0 && flen == 0) {
                    continue; /* skip blank lines */
                }
                fields[col][flen] = '\0';
                return col + 1;
            } else {
                if (flen < MAX_FLEN - 1) fields[col][flen++] = (char)c;
            }
        }
    }

    if (col > 0 || flen > 0) {
        fields[col][flen] = '\0';
        return col + 1;
    }
    return 0;
}

static int parse_double(const char *s, double *out) {
    char *end;
    if (!s || *s == '\0') return 0;
    errno = 0;
    double v = strtod(s, &end);
    if (errno != 0 || end == s) return 0;
    while (*end && isspace((unsigned char)*end)) end++;
    if (*end != '\0') return 0;
    *out = v;
    return 1;
}

static int is_dme_type(const char *type, const char *dme_freq, const char *dme_chan) {
    if (type && *type) {
        if (strstr(type, "DME") != NULL) return 1;
        if (strcasecmp(type, "VORTAC") == 0) return 1;
        if (strcasecmp(type, "TACAN") == 0) return 1;
    }
    if ((dme_freq && *dme_freq) || (dme_chan && *dme_chan)) {
        return 1;
    }
    return 0;
}

static void clean_token(const char *src, char *dst, size_t dstsz) {
    size_t i = 0;
    if (!src || !*src) {
        snprintf(dst, dstsz, "-");
        return;
    }
    for (; *src && i + 1 < dstsz; src++) {
        unsigned char ch = (unsigned char)*src;
        dst[i++] = (ch == '\t' || ch == '\n' || ch == '\r' || isspace(ch)) ? '_' : (char)ch;
    }
    dst[i] = '\0';
    if (i == 0) snprintf(dst, dstsz, "-");
}

int main(int argc, char **argv) {
    const char *infile = NULL;
    int has_bbox = 0;
    double lat_min = -90.0, lon_min = -180.0, lat_max = 90.0, lon_max = 180.0;
    int opt;

    while ((opt = getopt(argc, argv, "f:b:h")) != -1) {
        switch (opt) {
        case 'f':
            infile = optarg;
            break;
        case 'b':
            if (sscanf(optarg, "%lf,%lf,%lf,%lf", &lat_min, &lon_min, &lat_max, &lon_max) != 4) {
                fprintf(stderr, "Invalid bbox format. Expected latmin,lonmin,latmax,lonmax\n");
                return 1;
            }
            has_bbox = 1;
            break;
        case 'h':
        default:
            usage(argv[0]);
            return (opt == 'h') ? 0 : 1;
        }
    }

    FILE *fp = stdin;
    if (infile) {
        fp = fopen(infile, "r");
        if (!fp) {
            perror(infile);
            return 1;
        }
    }

    char fields[MAX_COLS][MAX_FLEN];
    int ncols = read_csv_record(fp, fields);
    if (ncols <= 0) {
        fprintf(stderr, "Error: empty CSV input\n");
        if (infile) fclose(fp);
        return 1;
    }

    /* Strip UTF-8 BOM if present */
    if ((unsigned char)fields[0][0] == 0xEF &&
        (unsigned char)fields[0][1] == 0xBB &&
        (unsigned char)fields[0][2] == 0xBF) {
        memmove(fields[0], fields[0] + 3, strlen(fields[0] + 3) + 1);
    }

    col_map_t cm = {-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
    for (int i = 0; i < ncols; i++) {
        if      (strcmp(fields[i], "ident") == 0)             cm.ident = i;
        else if (strcmp(fields[i], "type") == 0)              cm.type = i;
        else if (strcmp(fields[i], "latitude_deg") == 0)      cm.lat = i;
        else if (strcmp(fields[i], "longitude_deg") == 0)     cm.lon = i;
        else if (strcmp(fields[i], "elevation_ft") == 0)      cm.elev = i;
        else if (strcmp(fields[i], "dme_latitude_deg") == 0)  cm.dme_lat = i;
        else if (strcmp(fields[i], "dme_longitude_deg") == 0) cm.dme_lon = i;
        else if (strcmp(fields[i], "dme_elevation_ft") == 0)  cm.dme_elev = i;
        else if (strcmp(fields[i], "dme_frequency_khz") == 0) cm.dme_freq = i;
        else if (strcmp(fields[i], "dme_channel") == 0)       cm.dme_chan = i;
        else if (strcmp(fields[i], "usageType") == 0)         cm.usage = i;
        else if (strcmp(fields[i], "power") == 0)             cm.power = i;
    }

    if (cm.lat < 0 || cm.lon < 0 || cm.type < 0) {
        fprintf(stderr, "Error: required CSV columns (type, latitude_deg, longitude_deg) not found\n");
        if (infile) fclose(fp);
        return 1;
    }

    printf("# ident\tlat\tlon\telev_ft\tusage\tpower\ttype\n");

    long kept = 0;
    while ((ncols = read_csv_record(fp, fields)) > 0) {
        const char *type_s     = (cm.type >= 0 && cm.type < ncols) ? fields[cm.type] : "";
        const char *dme_freq_s = (cm.dme_freq >= 0 && cm.dme_freq < ncols) ? fields[cm.dme_freq] : "";
        const char *dme_chan_s = (cm.dme_chan >= 0 && cm.dme_chan < ncols) ? fields[cm.dme_chan] : "";

        if (!is_dme_type(type_s, dme_freq_s, dme_chan_s)) continue;

        double lat = 0.0, lon = 0.0, elev = 0.0;
        int ok_pos = 0;

        if (cm.dme_lat >= 0 && cm.dme_lon >= 0 &&
            cm.dme_lat < ncols && cm.dme_lon < ncols) {
            ok_pos = parse_double(fields[cm.dme_lat], &lat) &&
                     parse_double(fields[cm.dme_lon], &lon);
        }
        if (!ok_pos && cm.lat < ncols && cm.lon < ncols) {
            ok_pos = parse_double(fields[cm.lat], &lat) &&
                     parse_double(fields[cm.lon], &lon);
        }
        if (!ok_pos) continue;
        if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) continue;

        if (has_bbox) {
            if (lat < lat_min || lat > lat_max || lon < lon_min || lon > lon_max) continue;
        }

        int ok_elev = 0;
        if (cm.dme_elev >= 0 && cm.dme_elev < ncols) {
            ok_elev = parse_double(fields[cm.dme_elev], &elev);
        }
        if (!ok_elev && cm.elev >= 0 && cm.elev < ncols) {
            ok_elev = parse_double(fields[cm.elev], &elev);
        }
        if (!ok_elev) elev = 0.0;

        char ident[64], usage_s[64], power_s[64], type_clean[64];
        clean_token((cm.ident >= 0 && cm.ident < ncols) ? fields[cm.ident] : "", ident, sizeof(ident));
        clean_token((cm.usage >= 0 && cm.usage < ncols) ? fields[cm.usage] : "", usage_s, sizeof(usage_s));
        clean_token((cm.power >= 0 && cm.power < ncols) ? fields[cm.power] : "", power_s, sizeof(power_s));
        clean_token(type_s, type_clean, sizeof(type_clean));

        printf("%s\t%.6f\t%.6f\t%.1f\t%s\t%s\t%s\n",
               ident, lat, lon, elev, usage_s, power_s, type_clean);
        kept++;
    }

    fprintf(stderr, "Extracted %ld DME stations\n", kept);
    if (infile) fclose(fp);
    return 0;
}
