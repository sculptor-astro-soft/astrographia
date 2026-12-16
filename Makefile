# Sculptor Astro Core — the C core shared by the desktop apps of Sculptor Astro Soft
# (Astrometria, Photometria). C99 + libm, no GTK.
#
#   make          libsacore.a, for whoever prefers to link it
#   make check    the tests of the core (each one compiled straight from the sources)
#
# The apps usually do not use this Makefile: they have the core as a subtree and compile the
# files they need with their own flags (see README.md).
CC      ?= cc
CFLAGS  ?= -O2 -g
WARN     = -std=gnu99 -Wall -Wextra -Wno-format-truncation
AR      ?= ar

SRC = fits.c stats.c detect.c psf.c wcs.c timeconv.c catalog.c match.c plate.c profile.c photband.c track.c \
      orbit.c hdrfix.c mpcorb.c sbdb.c sas_compat.c erfa/epv00.c erfa/plan94.c
OBJ = $(SRC:.c=.o)
TESTS = tests/core_test tests/centroid_test tests/orbit_test tests/mpcorb_test tests/uncert_test

all: libsacore.a

libsacore.a: $(OBJ)
	$(AR) rcs $@ $^

%.o: %.c *.h erfa/*.h
	$(CC) $(CFLAGS) $(WARN) -c -o $@ $<

tests/%: tests/%.c $(SRC) *.h
	$(CC) $(CFLAGS) $(WARN) -o $@ $< $(SRC) -lm

check: $(TESTS)
	@for t in $(TESTS); do ./$$t || exit 1; done

test: check

clean:
	rm -f $(OBJ) libsacore.a $(TESTS)

.PHONY: all check test clean
