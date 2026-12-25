CC      = cc
CFLAGS  = -std=c99 -O2 -Wall -Wextra -Wpedantic -Ivendor
VCFLAGS = -std=c99 -O2 -Ivendor
LDFLAGS = -lm -lpthread

BINS = navaids2dme dme_grid asc2kml

all: $(BINS)

navaids2dme: src/navaids2dme.c
	$(CC) $(CFLAGS) -o navaids2dme src/navaids2dme.c

vendor/geodesic.o: vendor/geodesic.c vendor/geodesic.h
	$(CC) $(VCFLAGS) -c -o vendor/geodesic.o vendor/geodesic.c

dme_grid: src/dme_grid.c vendor/geodesic.o
	$(CC) $(CFLAGS) -o dme_grid src/dme_grid.c vendor/geodesic.o $(LDFLAGS)

asc2kml: src/asc2kml.c
	$(CC) $(CFLAGS) -o asc2kml src/asc2kml.c $(LDFLAGS)

clean:
	rm -f $(BINS) vendor/geodesic.o

.PHONY: all clean
