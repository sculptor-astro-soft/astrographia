# Astrometria — GTK2 + Cairo. Builds on Slackware 15.0 (gtk+2 2.24) and any Linux with GTK 2.24.
PREFIX  ?= /usr/local
DATADIR ?= $(PREFIX)/share/astrometria
LOCALEDIR ?= $(PREFIX)/share/locale
CC      ?= cc
CFLAGS  ?= -O2 -g
WARN     = -std=gnu99 -Wall -Wextra -Wno-format-truncation -DGETTEXT_PACKAGE='"astrometria"' -DLOCALEDIR='"$(LOCALEDIR)"' -DDATADIR='"$(DATADIR)"'
# Without the GTK 2 development files pkg-config returns nothing and the compiler stops at "glib.h: No such file".
# Better to say what is missing (only "make clean" works without it).
ifeq ($(filter clean,$(MAKECMDGOALS)),)
ifneq ($(shell pkg-config --exists gtk+-2.0 2>/dev/null && echo si),si)
$(error Faltan pkg-config o los archivos de desarrollo de GTK 2 (gtk+-2.0). Debian/Ubuntu: sudo apt install build-essential pkg-config libgtk2.0-dev gettext ; Fedora: sudo dnf install gcc make pkgconf-pkg-config gtk2-devel gettext ; Slackware 15: vienen con gtk+2)
endif
# the translations are compiled with msgfmt (GNU gettext)
ifeq ($(shell command -v msgfmt 2>/dev/null),)
$(error Falta msgfmt para compilar las traducciones. Debian/Ubuntu: sudo apt install gettext ; Fedora: sudo dnf install gettext ; Slackware 15: paquete gettext-tools)
endif
endif
GTKFLAGS = $(shell pkg-config --cflags gtk+-2.0) -DGLIB_DISABLE_DEPRECATION_WARNINGS
LIBS     = $(shell pkg-config --libs gtk+-2.0) -lm

# Languages: the text in the sources is Spanish; po/<lang>.po translates it (see po/README)
LINGUAS = en fr pt
MO      = $(LINGUAS:%=locale/%/LC_MESSAGES/astrometria.mo)

# core/: Sculptor Astro Core (github.com/sculptor-astro-soft/sculptor-astro-core), a git subtree shared with
# Photometria; C99 + libm only, no GTK. Its own tests live in core/tests (also: make -C core check)
CORE = core/fits.o core/stats.o core/detect.o core/psf.o core/wcs.o core/timeconv.o core/catalog.o core/match.o core/plate.o core/profile.o core/photband.o core/track.o \
       core/orbit.o core/hdrfix.o core/mpcorb.o core/sbdb.o core/erfa/epv00.o core/erfa/plan94.o
APP  = astrometria

all: $(APP) $(MO)

APPOBJ = src/tasks.o src/astfield.o src/hdrfixui.o src/frame.o src/config.o src/reduce.o src/report.o src/repcheck.o src/obsparse.o src/orbreport.o src/platelog.o src/cli.o src/splash.o src/i18n.o src/app_icon.o src/about.o src/sculptor_icons.o src/main.o

$(APP): $(CORE) $(APPOBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

core/%.o: core/%.c core/*.h
	$(CC) $(CFLAGS) $(WARN) -c -o $@ $<

# ERFA (BSD-3), only the Earth and planet ephemerides
core/erfa/epv00.o core/erfa/plan94.o: core/erfa/%.o: core/erfa/%.c core/erfa/erfa_epv00.h
	$(CC) $(CFLAGS) -std=gnu99 -c -o $@ $<

core/orbit.o core/mpcorb.o core/sbdb.o: core/%.o: core/%.c core/*.h core/erfa/erfa_epv00.h
	$(CC) $(CFLAGS) $(WARN) -c -o $@ $<

src/frame.o: src/frame.c src/*.h core/*.h
	$(CC) $(CFLAGS) $(WARN) -c -o $@ $<

src/platelog.o: src/platelog.c src/*.h core/*.h
	$(CC) $(CFLAGS) $(WARN) -c -o $@ $<

src/report.o: src/report.c src/*.h core/*.h
	$(CC) $(CFLAGS) $(WARN) -c -o $@ $<

# these use GLib (key files, user folders) but not GTK
src/cli.o src/config.o src/reduce.o src/obsparse.o src/orbreport.o src/repcheck.o src/astfield.o: src/%.o: src/%.c src/*.h core/*.h
	$(CC) $(CFLAGS) $(WARN) $(GTKFLAGS) -c -o $@ $<

src/tasks.o src/hdrfixui.o src/splash.o src/i18n.o src/app_icon.o src/about.o src/sculptor_icons.o: src/%.o: src/%.c src/*.h
	$(CC) $(CFLAGS) $(WARN) $(GTKFLAGS) -c -o $@ $<

src/main.o: src/main.c src/*.h core/*.h
	$(CC) $(CFLAGS) $(WARN) $(GTKFLAGS) -c -o $@ $<

locale/%/LC_MESSAGES/astrometria.mo: po/%.po
	@mkdir -p $(dir $@)
	msgfmt -c -o $@ $<

# po/astrometria.pot from the sources, and the translations brought up to date with it
pot:
	xgettext --from-code=UTF-8 -k_ -kN_ -kg_dngettext:2,3 -kC_:1c,2 --add-comments=TRANSLATORS: --package-name=Astrometria \
	  --msgid-bugs-address=https://github.com/sculptor-astro-soft/astrometria/issues -o po/astrometria.pot core/*.c src/*.c
update-po: pot
	for l in $(LINGUAS); do msgmerge -q --backup=none -U po/$$l.po po/astrometria.pot; msgattrib --no-obsolete -o po/$$l.po po/$$l.po; done

# the tests use only the core: no GTK and no display needed
core/tests/core_test: core/tests/core_test.c $(CORE)
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm

tests/report_test: tests/report_test.c src/report.o src/repcheck.o src/obsparse.o src/config.o $(CORE)
	$(CC) $(CFLAGS) $(WARN) $(GTKFLAGS) -o $@ $^ $(shell pkg-config --libs glib-2.0) -lm

core/tests/orbit_test: core/tests/orbit_test.c $(CORE)
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm

core/tests/mpcorb_test: core/tests/mpcorb_test.c $(CORE)
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm

tests/plate_test: tests/plate_test.c src/frame.o src/platelog.o src/config.o $(CORE)
	$(CC) $(CFLAGS) $(WARN) $(GTKFLAGS) -o $@ $^ $(shell pkg-config --libs glib-2.0) -lm

core/tests/centroid_test: core/tests/centroid_test.c $(CORE)
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm

core/tests/uncert_test: core/tests/uncert_test.c $(CORE)
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm

tests/astfield_test: tests/astfield_test.c src/astfield.o src/orbreport.o src/obsparse.o src/report.o src/repcheck.o src/config.o $(CORE)
	$(CC) $(CFLAGS) $(WARN) $(GTKFLAGS) -o $@ $^ $(shell pkg-config --libs glib-2.0) -lm

check: core/tests/core_test core/tests/centroid_test tests/report_test core/tests/orbit_test core/tests/mpcorb_test core/tests/uncert_test tests/plate_test tests/astfield_test
	./core/tests/core_test
	./core/tests/centroid_test
	./tests/report_test
	./core/tests/orbit_test
	./core/tests/mpcorb_test
	./core/tests/uncert_test
	./tests/plate_test
	./tests/astfield_test

# El mismo nombre que en las demás apps de la familia
test: check

# a synthetic series to try the program: make demo && ./astrometria demo/*.fits
tests/make_series: tests/make_series.c $(CORE)
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm

demo: tests/make_series
	./tests/make_series demo

install: $(APP) $(MO)
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(DATADIR)/themes $(DESTDIR)$(DATADIR)/icons \
	  $(DESTDIR)$(PREFIX)/share/applications
	install -m 755 $(APP) $(DESTDIR)$(PREFIX)/bin/
	install -m 644 data/themes/* $(DESTDIR)$(DATADIR)/themes/
	install -m 644 data/icons/* $(DESTDIR)$(DATADIR)/icons/
	for l in $(LINGUAS); do install -d $(DESTDIR)$(LOCALEDIR)/$$l/LC_MESSAGES; \
	  install -m 644 locale/$$l/LC_MESSAGES/astrometria.mo $(DESTDIR)$(LOCALEDIR)/$$l/LC_MESSAGES/; done
	install -d $(DESTDIR)$(DATADIR)/fonts
	install -m 644 data/fonts/* $(DESTDIR)$(DATADIR)/fonts/
	sed "s|@DATADIR@|$(DATADIR)|" astrometria.desktop > $(DESTDIR)$(PREFIX)/share/applications/astrometria.desktop
	chmod 644 $(DESTDIR)$(PREFIX)/share/applications/astrometria.desktop
	$(MAKE) install-icon
	install -m 755 uninstall.sh $(DESTDIR)$(DATADIR)/uninstall.sh
	@if [ -z "$(DESTDIR)" ] && [ -x $(PREFIX)/bin/astrographia ]; then \
	  echo; echo "Aviso: sigue instalada la versión con el nombre anterior (Astrographia)."; \
	  echo "Para sacarla sin perder la configuración ni las órbitas descargadas:"; \
	  echo "  $(PREFIX)/share/astrographia/uninstall.sh --keep-data"; echo; fi

# The icon of Astrometria: the drawing of its splash medallion (art/icon, made by `make icon`)
ICON_SIZES = 16 22 24 32 48 64 128 256
install-icon:
	for s in $(ICON_SIZES); do install -d $(DESTDIR)$(PREFIX)/share/icons/hicolor/$${s}x$${s}/apps; \
	  install -m 644 art/icon/astrometria-$$s.png $(DESTDIR)$(PREFIX)/share/icons/hicolor/$${s}x$${s}/apps/astrometria.png; done
	install -d $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps
	install -m 644 art/icon/astrometria.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/
# si ya hay una caché de íconos en este PREFIX, se rehace: con una caché vieja el menú no ve el ícono nuevo
	if [ -z "$(DESTDIR)" ] && { [ -f $(PREFIX)/share/icons/hicolor/index.theme ] || \
	     [ -f $(PREFIX)/share/icons/hicolor/icon-theme.cache ]; }; then \
	  gtk-update-icon-cache -q -f -t $(PREFIX)/share/icons/hicolor || true; fi

# Redraws art/icon and src/app_icon_img.h (needs rsvg-convert)
icon:
	python3 tools/app_icon.py art/splash/astrometria-cielo.svg astrometria art/icon && mv art/icon/app_icon_img.h src/

# Lo instalado, sin preguntar y sin tocar los archivos del usuario (para eso, ./uninstall.sh).
# Con un PREFIX en la carpeta personal, deja la carpeta de datos si también tiene archivos del usuario.
uninstall:
	sh uninstall.sh --prefix $(DESTDIR)$(PREFIX) --keep-data --yes

clean:
	rm -rf locale
	rm -f core/*.o src/*.o $(APP) core/erfa/*.o core/tests/core_test core/tests/centroid_test core/tests/orbit_test core/tests/mpcorb_test core/tests/uncert_test tests/report_test tests/plate_test tests/astfield_test tests/make_series

.PHONY: icon install-icon all check test demo install uninstall clean pot update-po
