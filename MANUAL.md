# dmedme User Manual

## 1. Overview

`dmedme` determines where a two-station DME-DME position fix (crosscut) can and cannot be obtained for a given aircraft altitude.

At every point on a regular WGS84 latitude/longitude grid, the solver determines which DME stations are within radio line-of-sight (up to an optional system range cap), measures the exact geodesic azimuth to each reachable station, and finds the **best crossing angle** among all visible pairs.

### Geometry of a DME-DME Crosscut

Position error scales roughly with `1 / sin(theta)`, where `theta` is the angle subtended at the aircraft by two DME stations. Both very small angles (`theta -> 0 deg`) and near-collinear opposite stations (`theta -> 180 deg`) cause the two distance circles to intersect nearly tangentially, degrading cross-track accuracy.

Following ICAO Doc 9613 (PBN / DME-DME RNAV), the default acceptable crossing angle is **30° to 150°**. Because `theta` and `180° - theta` produce identical intersection geometry, `dme_grid` folds angles into `[0°, 90°]` (`if theta > 90, theta = 180 - theta`) and records the maximum folded angle achievable at each grid point.

---

## 2. Directory Layout

```text
dmedme/
├── Makefile
├── README.md
├── MANUAL.md
├── vendor/
│   ├── geodesic.c      # Karney's WGS84 geodesic solver
│   └── geodesic.h
├── src/
│   ├── navaids2dme.c   # CSV parser and DME extractor
│   ├── dme_grid.c      # Multi-threaded geodesic grid solver
│   └── asc2kml.c       # ESRI .asc -> PNG + KML renderer
└── data/
    └── navaids.csv     # OurAirports navaids dataset
```

---

## 3. Command Reference

### `navaids2dme`

Reads an OurAirports `navaids.csv` file and writes a tab-separated list of DME stations.

#### Synopsis

```sh
navaids2dme [-f navaids.csv] [-b latmin,lonmin,latmax,lonmax] [-h]
```

#### Options

- `-f <file>`  
  Input CSV file. Reads from `stdin` if omitted.
- `-b <latmin,lonmin,latmax,lonmax>`  
  Filter stations to a decimal-degree bounding box (e.g., `-b 26,-22,78,45`). Include a margin of ~5°–10° outside your target evaluation grid so edge regions can see external DMEs.
- `-h`  
  Print usage summary and exit.

#### Extraction Rules

1. Columns are matched by CSV header name (`type`, `latitude_deg`, `longitude_deg`, `elevation_ft`, `dme_latitude_deg`, `dme_longitude_deg`, `dme_elevation_ft`, `dme_frequency_khz`, `dme_channel`, `usageType`, `power`, `ident`).
2. Rows are kept if `type` contains `DME`, equals `VORTAC` or `TACAN` (case-insensitive), or has a non-empty `dme_frequency_khz` / `dme_channel`.
3. `dme_latitude_deg` and `dme_longitude_deg` are used when present, falling back to `latitude_deg` and `longitude_deg`.
4. `dme_elevation_ft` falls back to `elevation_ft`, then `0.0` if missing.
5. Empty metadata fields (`ident`, `usage`, `power`, `type`) are emitted as `-`.

#### Output Format (TSV)

```text
# ident	lat	lon	elev_ft	usage	power	type
LAM	51.646111	0.151667	200.0	BOTH	HIGH	VOR-DME
```

---

### `dme_grid`

Reads a DME TSV table and computes the best folded crossing angle at every point on a regular lat/lon grid. Writes an ESRI ASCII Grid (`.asc`) to `stdout`.

#### Synopsis

```sh
dme_grid [-a alt_ft] [-s step_deg] [-b latmin,lonmin,latmax,lonmax]
         [-c cap_nm] [-l low_nm] [-m min_nm] [-k factor]
         [-j threads] [-f dmes.tsv] [-h]
```

#### Options

- `-a <alt_ft>` (default: `10000`)  
  Assumed aircraft altitude in feet MSL.
- `-s <step_deg>` (default: `0.05`)  
  Grid spacing in degrees. At mid-European latitudes (~50°N), `0.05°` is roughly 3.0 NM N–S by 1.9 NM E–W.
- `-b <latmin,lonmin,latmax,lonmax>` (default: `34,-12,72,35`)  
  Grid bounding box in decimal degrees.
- `-c <cap_nm>` (default: `200`)  
  Maximum usable DME range cap in nautical miles. Set to `0` to disable the cap and use pure line-of-sight.
- `-l <low_nm>` (default: `0`)  
  Optional lower range cap in NM for stations marked `LOW` power or `TERMINAL` usage (e.g., `-l 40`). `0` uses `-c`.
- `-m <min_nm>` (default: `0`)  
  Minimum distance from a station in NM (e.g., `-m 3` to exclude overhead cone-of-confusion / steep slant-range distortion).
- `-k <factor>` (default: `1.23`)  
  Radio line-of-sight constant in `R_nm = k * (sqrt(h_tx_ft) + sqrt(h_rx_ft))`. (`1.23` corresponds to standard `4/3` effective Earth radius; some ATPL manuals use `1.25`.)
- `-j <threads>` (default: auto)  
  Number of POSIX worker threads. Defaults to the number of online CPUs detected via `sysconf(_SC_NPROCESSORS_ONLN)`.
- `-f <file>`  
  Input TSV file. Reads from `stdin` if omitted.
- `-h`  
  Print usage summary and exit.

#### Output Format (ESRI ASCII Grid)

- Header uses `xllcenter`, `yllcenter`, `cellsize`, and `NODATA_value -9999`.
- Cell values:
  - `-1.00`: Fewer than 2 DME stations within range.
  - `0.00` to `90.00`: Best folded crossing angle in degrees among all visible DME pairs.

---

### `asc2kml`

Converts an ESRI ASCII Grid (`.asc`) into an RGBA PNG image and a matching Google Earth `.kml` overlay.

#### Synopsis

```sh
asc2kml [-o prefix] [-t deg] [-m mode] [-f grid.asc] [-h]
```

#### Options

- `-o <prefix>` (default: `dme_coverage`)  
  Output filename prefix; creates `<prefix>.png` and `<prefix>.kml`.
- `-t <deg>` (default: `30`)  
  Minimum acceptable folded crossing angle in `cutoff` mode.
- `-m <mode>` (default: `cutoff`)  
  Rendering mode:
  - `cutoff`: Red (`< 2` DMEs), Orange (`2+` DMEs but `< threshold`), Transparent (`>= threshold`).
  - `heatmap`: Dark purple/red (`< 2` DMEs), continuous gradient from red (`0°`) through yellow (`45°`) to green (`90°`).
- `-f <file>`  
  Input `.asc` file. Reads from `stdin` if omitted.
- `-h`  
  Print usage summary and exit.

#### Notes on PNG & KMZ Size

`asc2kml` writes a standard uncompressed (DEFLATE-stored) PNG so that no external `zlib`/`libpng` dependency is needed. A `0.05°` Europe grid produces a ~2.8 MB PNG, which compresses to ~15–35 KB when packaged into a `.kmz`:

```sh
zip -9 output.kmz output.kml output.png
```

---

## 4. Common Recipes

### Batch-generate multiple flight levels (POSIX `sh`)

```sh
./navaids2dme -b 26,-22,78,45 < data/navaids.csv > dmes.tsv

for fl in 010 030 050 100 200; do
    alt=$((10#$fl * 100)) 2>/dev/null || alt=$(expr "$fl" \* 100)
    ./dme_grid -a "$alt" -s 0.05 -b 34,-12,72,35 -c 200 < dmes.tsv > "fl${fl}.asc"
    ./asc2kml -t 30 -o "fl${fl}_30deg" < "fl${fl}.asc"
    zip -9 "fl${fl}_30deg.kmz" "fl${fl}_30deg.kml" "fl${fl}_30deg.png"
done
```

*(Note: in strict POSIX/FreeBSD `sh`, use `expr "$fl" \* 100` rather than `10#$fl`, as shown in the fallback above, to avoid octal interpretation of `010`.)*

### Re-render an existing grid at a stricter angle without re-running geodesics

```sh
./asc2kml -t 45 -o fl100_45deg < fl100.asc
./asc2kml -m heatmap -o fl100_heat < fl100.asc
```

### Model conservative terminal-DME range limits

```sh
./dme_grid -a 5000 -c 200 -l 40 -m 3 < dmes.tsv > fl050_conservative.asc
```

---

## 5. Technical Notes

- **Spatial prefiltering:** Before calling Karney's `geod_inverse()`, `dme_grid` checks the 3D unit-sphere dot product against a conservative angular bound (incorporating a ~1.4° margin for WGS84 ellipsoidal flattening), skipping out-of-range stations in a few nanoseconds.
- **Coordinate alignment:** `dme_grid` emits cell centers (`xllcenter`/`yllcenter`). `asc2kml` expands `<LatLonBox>` by half a cell in all four directions so pixel edges align cleanly in Google Earth with no half-pixel drift.
- **Grid coarseness vs. memory:** At `0.05°` over Europe (`34–72°N`, `-12–35°E`), the grid is `941 x 761` (~716k cells, ~2.8 MB RAM). At `0.01°`, it is `4701 x 3801` (~17.8M cells, ~71 MB RAM).
