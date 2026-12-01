# Astrographia — GTK2 + Cairo. Builds on Slackware 15.0 (gtk+2 2.24) and any Linux with GTK 2.24.
PREFIX  ?= /usr/local
DATADIR ?= $(PREFIX)/share/astrographia
CC      ?= cc
CFLAGS  ?= -O2 -g
WARN     = -std=gnu99 -Wall -Wextra -Wno-format-truncation
# Without the GTK 2 development files pkg-config returns nothing and the compiler stops at "glib.h: No such file".
# Better to say what is missing (only "make clean" works without it).
ifeq ($(filter clean,$(MAKECMDGOALS)),)
ifneq ($(shell pkg-config --exists gtk+-2.0 2>/dev/null && echo si),si)
$(error Faltan pkg-config o los archivos de desarrollo de GTK 2 (gtk+-2.0). Debian/Ubuntu: sudo apt install build-essential pkg-config libgtk2.0-dev ; Fedora: sudo dnf install gcc make pkgconf-pkg-config gtk2-devel ; Slackware 15: vienen con gtk+2)
endif
endif
GTKFLAGS = $(shell pkg-config --cflags gtk+-2.0) -DGLIB_DISABLE_DEPRECATION_WARNINGS
LIBS     = $(shell pkg-config --libs gtk+-2.0) -lm

# core/: shared with Photometria; C99 + libm only, no GTK
CORE = core/fits.o core/stats.o core/detect.o core/psf.o core/wcs.o core/timeconv.o core/catalog.o core/match.o core/plate.o core/profile.o core/photband.o \
       core/orbit.o core/erfa/epv00.o core/erfa/plan94.o
APP  = astrographia

all: $(APP)

APPOBJ = src/frame.o src/config.o src/reduce.o src/report.o src/obsparse.o src/orbreport.o src/platelog.o src/cli.o src/splash.o src/main.o

$(APP): $(CORE) $(APPOBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

core/%.o: core/%.c core/*.h
	$(CC) $(CFLAGS) $(WARN) -c -o $@ $<

# ERFA (BSD-3), only the Earth and planet ephemerides
core/erfa/epv00.o core/erfa/plan94.o: core/erfa/%.o: core/erfa/%.c core/erfa/erfa_epv00.h
	$(CC) $(CFLAGS) -std=gnu99 -c -o $@ $<

core/orbit.o: core/orbit.c core/*.h core/erfa/erfa_epv00.h
	$(CC) $(CFLAGS) $(WARN) -c -o $@ $<

src/frame.o: src/frame.c src/*.h core/*.h
	$(CC) $(CFLAGS) $(WARN) -c -o $@ $<

src/platelog.o: src/platelog.c src/*.h core/*.h
	$(CC) $(CFLAGS) $(WARN) -c -o $@ $<

src/report.o: src/report.c src/*.h core/*.h
	$(CC) $(CFLAGS) $(WARN) -c -o $@ $<

# these use GLib (key files, user folders) but not GTK
src/cli.o src/config.o src/reduce.o src/obsparse.o src/orbreport.o: src/%.o: src/%.c src/*.h core/*.h
	$(CC) $(CFLAGS) $(WARN) $(GTKFLAGS) -c -o $@ $<

src/splash.o: src/splash.c src/splash.h
	$(CC) $(CFLAGS) $(WARN) $(GTKFLAGS) -c -o $@ $<

src/main.o: src/main.c src/*.h core/*.h
	$(CC) $(CFLAGS) $(WARN) $(GTKFLAGS) -DDATADIR='"$(DATADIR)"' -c -o $@ $<

# the tests use only the core: no GTK and no display needed
tests/core_test: tests/core_test.c $(CORE)
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm

tests/report_test: tests/report_test.c src/report.o src/obsparse.o src/config.o $(CORE)
	$(CC) $(CFLAGS) $(WARN) $(GTKFLAGS) -o $@ $^ $(shell pkg-config --libs glib-2.0) -lm

tests/orbit_test: tests/orbit_test.c $(CORE)
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm

check: tests/core_test tests/report_test tests/orbit_test
	./tests/core_test
	./tests/report_test
	./tests/orbit_test

# a synthetic series to try the program: make demo && ./astrographia demo/*.fits
tests/make_series: tests/make_series.c $(CORE)
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm

demo: tests/make_series
	./tests/make_series demo

install: $(APP)
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(DATADIR)/themes $(DESTDIR)$(DATADIR)/icons \
	  $(DESTDIR)$(PREFIX)/share/applications
	install -m 755 $(APP) $(DESTDIR)$(PREFIX)/bin/
	install -m 644 data/themes/* $(DESTDIR)$(DATADIR)/themes/
	install -m 644 data/icons/* $(DESTDIR)$(DATADIR)/icons/
	sed "s|@DATADIR@|$(DATADIR)|" astrographia.desktop > $(DESTDIR)$(PREFIX)/share/applications/astrographia.desktop
	chmod 644 $(DESTDIR)$(PREFIX)/share/applications/astrographia.desktop

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/$(APP) $(DESTDIR)$(PREFIX)/share/applications/astrographia.desktop
	rm -rf $(DESTDIR)$(DATADIR)

clean:
	rm -f core/*.o src/*.o $(APP) tests/core_test tests/report_test tests/make_series

.PHONY: all check demo install uninstall clean
