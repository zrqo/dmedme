# dmedme

Portable C99 tools to compute theoretical **DME-DME crosscut coverage** across a geographic region and visualize dead zones in **Google Earth** or **QGIS**.

Built with zero external library dependencies beyond Charles Karney's two-file C geodesic library (`geodesic.c` / `geodesic.h`), using POSIX threads for fast multi-core evaluation across FreeBSD, macOS (Apple Silicon & Intel), and Linux (x86_64 & ARM64).

## Tools

Following the UNIX pipeline philosophy, the suite consists of three small programs:

1. **`navaids2dme`** — Parses OurAirports `navaids.csv`, extracts DME-capable navaids, resolves collocated DME coordinates/elevations, and emits a normalized TSV table.
2. **`dme_grid`** — Evaluates WGS84 line-of-sight visibility and best inter-station crossing angles across a lat/lon grid, outputting an ESRI ASCII Grid (`.asc`).
3. **`asc2kml`** — Renders an `.asc` grid into an RGBA PNG and KML `<GroundOverlay>` (`.kml` + `.png`, easily zipped into `.kmz`).

## Prerequisites

- A C99 compiler (`clang` or `gcc`) and `make` (works with BSD `make` and GNU `make`).
- **Karney's C geodesic library** (`geodesic.c` and `geodesic.h` from [`geographiclib/geographiclib-c`](https://github.com/geographiclib/geographiclib-c), MIT License), placed in `vendor/`.
- **OurAirports `navaids.csv`** (public domain), placed in `data/navaids.csv`.

## Build

```sh
git clone <your-repo-url> dmedme
cd dmedme

# Place vendor/geodesic.c and vendor/geodesic.h in vendor/
make
```

Tested on FreeBSD (`clang` / BSD `make`), and portable to macOS (ARM64/x86_64) and Linux (`gcc`/`clang`).

## Quick Start

```sh
# 1. Extract DMEs (include a ~5-10 deg buffer around your target area)
./navaids2dme -b 26,-22,78,45 < data/navaids.csv > dmes.tsv

# 2. Compute coverage at 5,000 ft on a 0.05 deg European grid
./dme_grid -a 5000 -s 0.05 -b 34,-12,72,35 < dmes.tsv > fl050.asc

# 3. Render Google Earth overlay (ICAO 30-150 deg crossing-angle rule)
./asc2kml -t 30 -o fl050_30deg < fl050.asc

# Optional: package as a compact single-file KMZ for Google Earth
zip -9 fl050_30deg.kmz fl050_30deg.kml fl050_30deg.png
```

### Viewing Results

- **Google Earth Pro:** Open `fl050_30deg.kmz` (or `fl050_30deg.kml` with `fl050_30deg.png` in the same directory).
  - **Red:** Fewer than 2 DMEs within range.
  - **Orange:** 2+ DMEs in range, but crossing angle is outside 30°–150°.
  - **Transparent:** Valid DME-DME crosscut obtainable.
- **QGIS:** Drag and drop `fl050.asc` directly into QGIS to inspect exact crossing angles at any coordinate, style custom color ramps, or extract contour lines.

## Limitations

- Uses a **smooth-earth** radio line-of-sight model (`1.23 * (sqrt(h_tx) + sqrt(h_rx))`, capped at 200 NM by default).
- Does **not** model terrain shielding (mountains), individual station Designated Operational Coverage (DOC) polygons, or NOTAMs/outages.
- Assumes OurAirports metadata completeness (missing station elevations default to `0 ft`).

## Credits & License

- Geodesic calculations use Charles Karney's `geodesic.c` / `geodesic.h` (MIT License).
- Navaid input format targets OurAirports `navaids.csv` (Public Domain).
