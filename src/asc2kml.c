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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s [options] [-f grid.asc]\n"
        "  -o <prefix>   Output prefix for .png and .kml (default: dme_coverage)\n"
        "  -t <deg>      Minimum crossing angle threshold (default: 30)\n"
        "  -m <mode>     'cutoff' (default) or 'heatmap'\n"
        "  -f <file>     Input ESRI .asc file (default: stdin)\n",
        prog);
}

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xff);
    p[1] = (uint8_t)((v >> 16) & 0xff);
    p[2] = (uint8_t)((v >>  8) & 0xff);
    p[3] = (uint8_t)(v & 0xff);
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *buf, size_t len) {
    crc = ~crc;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1) ? ((crc >> 1) ^ 0xEDB88320U) : (crc >> 1);
        }
    }
    return ~crc;
}

static void write_chunk(FILE *fp, const char type[4], const uint8_t *data, uint32_t len) {
    uint8_t hdr[8];
    put_be32(hdr, len);
    memcpy(hdr + 4, type, 4);
    fwrite(hdr, 1, 8, fp);
    if (len > 0) fwrite(data, 1, len, fp);

    uint32_t crc = crc32_update(0, (const uint8_t *)type, 4);
    if (len > 0) crc = crc32_update(crc, data, len);
    uint8_t crc_be[4];
    put_be32(crc_be, crc);
    fwrite(crc_be, 1, 4, fp);
}

/* Self-contained uncompressed DEFLATE-stored RGBA PNG writer */
static int write_png_rgba(const char *path, int w, int h, const uint8_t *rgba) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        perror(path);
        return -1;
    }

    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    fwrite(sig, 1, 8, fp);

    uint8_t ihdr[13];
    put_be32(ihdr + 0, (uint32_t)w);
    put_be32(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8;  /* bit depth */
    ihdr[9] = 6;  /* RGBA */
    ihdr[10] = 0; /* compression */
    ihdr[11] = 0; /* filter */
    ihdr[12] = 0; /* interlace */
    write_chunk(fp, "IHDR", ihdr, 13);

    size_t row_bytes = 1 + (size_t)w * 4;
    size_t raw_len = (size_t)h * row_bytes;
    uint8_t *raw = malloc(raw_len);
    if (!raw) {
        fclose(fp);
        return -1;
    }

    for (int y = 0; y < h; y++) {
        uint8_t *dst = raw + (size_t)y * row_bytes;
        dst[0] = 0; /* filter type 0: None */
        memcpy(dst + 1, rgba + (size_t)y * (size_t)w * 4, (size_t)w * 4);
    }

    /* Adler-32 over raw uncompressed stream */
    uint32_t s1 = 1, s2 = 0;
    for (size_t i = 0; i < raw_len; i++) {
        s1 = (s1 + raw[i]) % 65521U;
        s2 = (s2 + s1) % 65521U;
    }
    uint32_t adler = (s2 << 16) | s1;

    size_t nblocks = (raw_len + 65534) / 65535;
    if (nblocks == 0) nblocks = 1;
    size_t zlen = 2 + nblocks * 5 + raw_len + 4;
    uint8_t *zbuf = malloc(zlen);
    if (!zbuf) {
        free(raw);
        fclose(fp);
        return -1;
    }

    size_t zp = 0;
    zbuf[zp++] = 0x78; /* zlib CMF */
    zbuf[zp++] = 0x01; /* zlib FLG */

    size_t off = 0;
    for (size_t b = 0; b < nblocks; b++) {
        size_t chunk = raw_len - off;
        if (chunk > 65535) chunk = 65535;
        int last = (b + 1 == nblocks);
        zbuf[zp++] = last ? 0x01 : 0x00;
        zbuf[zp++] = (uint8_t)(chunk & 0xff);
        zbuf[zp++] = (uint8_t)((chunk >> 8) & 0xff);
        uint16_t nlen = (uint16_t)(~chunk & 0xffff);
        zbuf[zp++] = (uint8_t)(nlen & 0xff);
        zbuf[zp++] = (uint8_t)((nlen >> 8) & 0xff);
        if (chunk > 0) {
            memcpy(zbuf + zp, raw + off, chunk);
            zp += chunk;
            off += chunk;
        }
    }
    put_be32(zbuf + zp, adler);
    zp += 4;

    write_chunk(fp, "IDAT", zbuf, (uint32_t)zp);
    write_chunk(fp, "IEND", NULL, 0);

    free(zbuf);
    free(raw);
    fclose(fp);
    return 0;
}

static const char *basename_only(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

int main(int argc, char **argv) {
    const char *prefix = "dme_coverage";
    const char *infile = NULL;
    double thresh = 30.0;
    int heatmap = 0;
    int opt;

    while ((opt = getopt(argc, argv, "o:t:m:f:h")) != -1) {
        switch (opt) {
        case 'o': prefix = optarg; break;
        case 't': thresh = atof(optarg); break;
        case 'm':
            if (strcmp(optarg, "heatmap") == 0) heatmap = 1;
            else if (strcmp(optarg, "cutoff") == 0) heatmap = 0;
            else { fprintf(stderr, "Unknown mode '%s'\n", optarg); return 1; }
            break;
        case 'f': infile = optarg; break;
        case 'h':
        default:
            usage(argv[0]);
            return (opt == 'h') ? 0 : 1;
        }
    }

    FILE *fp = stdin;
    if (infile) {
        fp = fopen(infile, "r");
        if (!fp) { perror(infile); return 1; }
    }

    int ncols = 0, nrows = 0, is_corner = 0;
    double xll = 0.0, yll = 0.0, cell = 0.0, nodata = -9999.0;
    char key[64];
    for (int i = 0; i < 6; i++) {
        double val;
        if (fscanf(fp, "%63s %lf", key, &val) != 2) {
            fprintf(stderr, "Invalid .asc header\n");
            if (infile) fclose(fp);
            return 1;
        }
        if      (strcmp(key, "ncols") == 0)        ncols = (int)val;
        else if (strcmp(key, "nrows") == 0)        nrows = (int)val;
        else if (strcmp(key, "xllcenter") == 0)    xll = val;
        else if (strcmp(key, "yllcenter") == 0)    yll = val;
        else if (strcmp(key, "xllcorner") == 0)  { xll = val; is_corner = 1; }
        else if (strcmp(key, "yllcorner") == 0)  { yll = val; is_corner = 1; }
        else if (strcmp(key, "cellsize") == 0)     cell = val;
        else if (strcmp(key, "NODATA_value") == 0) nodata = val;
    }

    if (ncols <= 0 || nrows <= 0 || cell <= 0.0) {
        fprintf(stderr, "Invalid grid dimensions\n");
        if (infile) fclose(fp);
        return 1;
    }

    size_t npix = (size_t)ncols * (size_t)nrows;
    uint8_t *rgba = malloc(npix * 4);
    if (!rgba) {
        fprintf(stderr, "Out of memory\n");
        if (infile) fclose(fp);
        return 1;
    }

    for (size_t i = 0; i < npix; i++) {
        double v;
        if (fscanf(fp, "%lf", &v) != 1) {
            fprintf(stderr, "Unexpected EOF reading grid data\n");
            free(rgba);
            if (infile) fclose(fp);
            return 1;
        }
        uint8_t r = 0, g = 0, b = 0, a = 0;
        if (fabs(v - nodata) < 1e-6) {
            a = 0;
        } else if (!heatmap) {
            if (v < 0.0) {
                r = 220; g = 30; b = 30; a = 165; /* < 2 stations */
            } else if (v < thresh) {
                r = 240; g = 145; b = 15; a = 145; /* poor angle */
            } else {
                a = 0; /* valid crosscut -> transparent */
            }
        } else {
            if (v < 0.0) {
                r = 120; g = 0; b = 40; a = 175;
            } else {
                double t = v / 90.0;
                if (t > 1.0) t = 1.0;
                if (t < 0.5) {
                    double u = t * 2.0;
                    r = 230; g = (uint8_t)(40 + 190 * u); b = 20;
                } else {
                    double u = (t - 0.5) * 2.0;
                    r = (uint8_t)(230 * (1.0 - u)); g = 210; b = (uint8_t)(20 + 40 * u);
                }
                a = 150;
            }
        }
        rgba[i * 4 + 0] = r;
        rgba[i * 4 + 1] = g;
        rgba[i * 4 + 2] = b;
        rgba[i * 4 + 3] = a;
    }
    if (infile) fclose(fp);

    char png_path[512], kml_path[512];
    snprintf(png_path, sizeof(png_path), "%s.png", prefix);
    snprintf(kml_path, sizeof(kml_path), "%s.kml", prefix);

    if (write_png_rgba(png_path, ncols, nrows, rgba) != 0) {
        free(rgba);
        return 1;
    }
    free(rgba);

    double shift = is_corner ? 0.0 : 0.5 * cell;
    double west  = xll - shift;
    double south = yll - shift;
    double east  = west + (double)ncols * cell;
    double north = south + (double)nrows * cell;

    FILE *kfp = fopen(kml_path, "w");
    if (!kfp) { perror(kml_path); return 1; }

    fprintf(kfp,
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<kml xmlns=\"http://www.opengis.net/kml/2.2\">\n"
        "  <GroundOverlay>\n"
        "    <name>%s</name>\n"
        "    <Icon>\n"
        "      <href>%s</href>\n"
        "    </Icon>\n"
        "    <LatLonBox>\n"
        "      <north>%.6f</north>\n"
        "      <south>%.6f</south>\n"
        "      <east>%.6f</east>\n"
        "      <west>%.6f</west>\n"
        "    </LatLonBox>\n"
        "  </GroundOverlay>\n"
        "</kml>\n",
        basename_only(prefix), basename_only(png_path),
        north, south, east, west);
    fclose(kfp);

    fprintf(stderr, "Wrote %s and %s (%dx%d)\n", png_path, kml_path, ncols, nrows);
    return 0;
}
