# Astrometria — GTK2 + Cairo. Builds on Slackware 15.0 (gtk+2 2.24) and any Linux with GTK 2.24.
PREFIX  ?= /usr/local
DATADIR ?= $(PREFIX)/share/astrometria
LOCALEDIR ?= $(PREFIX)/share/locale
CC      ?= cc
CFLAGS  ?= -O2 -g
WARN     = -std=gnu99 -Wall -Wextra -Wno-format-truncation -DGETTEXT_PACKAGE='"astrometria"' -DLOCALEDIR='"$(LOCALEDIR)"' -DDATADIR='"$(DATADIR)"'
# Without the GTK 2 development files pkg-config returns nothing and the compiler stops at "glib.h: No such file".
# Better to say what is missing (only "make clean" works without it).
# (make windows usa la GTK de la pila de Windows, WINROOT: ahí no hace falta la de Linux)
ifeq ($(filter clean,$(MAKECMDGOALS)),)
ifeq ($(WINROOT),)
ifneq ($(shell pkg-config --exists gtk+-2.0 2>/dev/null && echo si),si)
$(error Faltan pkg-config o los archivos de desarrollo de GTK 2 (gtk+-2.0). Debian/Ubuntu: sudo apt install build-essential pkg-config libgtk2.0-dev gettext ; Fedora: sudo dnf install gcc make pkgconf-pkg-config gtk2-devel gettext ; Slackware 15: vienen con gtk+2 ; FreeBSD: pkg install gtk2 pkgconf gettext-tools gmake)
endif
endif
# the translations are compiled with msgfmt (GNU gettext)
ifeq ($(shell command -v msgfmt 2>/dev/null),)
$(error Falta msgfmt para compilar las traducciones. Debian/Ubuntu: sudo apt install gettext ; Fedora: sudo dnf install gettext ; Slackware 15: paquete gettext-tools ; FreeBSD: pkg install gtk2 pkgconf gettext-tools gmake)
endif
endif
GTKFLAGS = $(shell pkg-config --cflags gtk+-2.0) -DGLIB_DISABLE_DEPRECATION_WARNINGS
LIBS     = $(shell pkg-config --libs gtk+-2.0) -lm

# FreeBSD y los otros BSD: gettext está en los paquetes (LOCALBASE), no en el sistema
include tools/sas-bsd.mk
WARN    += $(SAS_CPPFLAGS)
LIBS    += $(SAS_LIBS)

# Languages: the text in the sources is Spanish; po/<lang>.po translates it (see po/README)
LINGUAS = en fr pt
MO      = $(LINGUAS:%=locale/%/LC_MESSAGES/astrometria.mo)

# core/: Sculptor Astro Core (github.com/sculptor-astro-soft/sculptor-astro-core), a git subtree shared with
# Photometria; C99 + libm only, no GTK. Its own tests live in core/tests (also: make -C core check)
CORE = core/fits.o core/stats.o core/detect.o core/psf.o core/wcs.o core/timeconv.o core/catalog.o core/match.o core/plate.o core/profile.o core/photband.o core/track.o \
       core/orbit.o core/hdrfix.o core/mpcorb.o core/sbdb.o core/sas_compat.o core/erfa/epv00.o core/erfa/plan94.o
APP  = astrometria

all: $(APP) $(MO)

APPOBJ = src/tasks.o src/astfield.o src/hdrfixui.o src/frame.o src/config.o src/reduce.o src/report.o src/repcheck.o src/obsparse.o src/orbreport.o src/platelog.o src/cli.o src/splash.o src/i18n.o src/app_icon.o src/about.o src/sculptor_icons.o src/main.o

$(APP): $(CORE) $(APPOBJ)
	$(CC) $(LDFLAGS) $(SAS_CPPFLAGS) -o $@ $^ $(LIBS)

core/%.o: core/%.c core/*.h
	$(CC) $(CFLAGS) $(WARN) -c -o $@ $<

# ERFA (BSD-3), only the Earth and planet ephemerides
core/erfa/epv00.o core/erfa/plan94.o: core/erfa/%.o: core/erfa/%.c core/erfa/erfa_epv00.h
	$(CC) $(CFLAGS) $(SAS_CPPFLAGS) -std=gnu99 -c -o $@ $<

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
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm $(SAS_LIBS)

tests/report_test: tests/report_test.c src/report.o src/repcheck.o src/obsparse.o src/config.o $(CORE)
	$(CC) $(CFLAGS) $(WARN) $(GTKFLAGS) -o $@ $^ $(shell pkg-config --libs glib-2.0) -lm $(SAS_LIBS)

core/tests/orbit_test: core/tests/orbit_test.c $(CORE)
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm $(SAS_LIBS)

core/tests/mpcorb_test: core/tests/mpcorb_test.c $(CORE)
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm $(SAS_LIBS)

tests/plate_test: tests/plate_test.c src/frame.o src/platelog.o src/config.o $(CORE)
	$(CC) $(CFLAGS) $(WARN) $(GTKFLAGS) -o $@ $^ $(shell pkg-config --libs glib-2.0) -lm $(SAS_LIBS)

core/tests/centroid_test: core/tests/centroid_test.c $(CORE)
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm $(SAS_LIBS)

core/tests/uncert_test: core/tests/uncert_test.c $(CORE)
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm $(SAS_LIBS)

tests/astfield_test: tests/astfield_test.c src/astfield.o src/orbreport.o src/obsparse.o src/report.o src/repcheck.o src/config.o $(CORE)
	$(CC) $(CFLAGS) $(WARN) $(GTKFLAGS) -o $@ $^ $(shell pkg-config --libs glib-2.0) -lm $(SAS_LIBS)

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
	$(CC) $(CFLAGS) $(WARN) -o $@ $^ -lm $(SAS_LIBS)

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

# ---------------------------------------------------------------- Windows
# Desde Linux, con MinGW-w64 y la pila de GTK2 para Windows 7 que arma observatorium/windows/build-deps.sh:
#   make windows WINROOT=…/observatorium/windows/build/i686/root
# Deja en build-win/ astrometria.exe, las pruebas (build-win/tests/) y las traducciones. El zip con todo lo
# que hace falta para abrirlo (DLL, tema, fuentes, curl) lo arma observatorium/windows/make-app.sh.
# core/sas_compat.h entra en todos los archivos con -include: lo de Windows no ensucia el código común.
# -Wno-format: GCC revisa los formatos con las reglas de msvcrt (sin %zu), pero GLib y libintl usan su propio
# printf, que sí los entiende; los formatos ya los revisa la compilación de Linux.
WINHOST ?= i686-w64-mingw32
WINROOT ?=
WB      := build-win
WPKG     = PKG_CONFIG_LIBDIR=$(WINROOT)/lib/pkgconfig PKG_CONFIG_PATH= PKG_CONFIG_SYSROOT_DIR= pkg-config
WCC      = $(WINHOST)-gcc
WCFLAGS  = -O2 -g -fno-omit-frame-pointer -std=gnu99 -D_FILE_OFFSET_BITS=64 -D_WIN32_WINNT=0x0601 -DWINVER=0x0601 \
           -D__USE_MINGW_ANSI_STDIO=1 -mms-bitfields $(if $(filter i686%,$(WINHOST)),-march=i686 -msse2 -mfpmath=sse) \
           -Wall -Wextra -Wno-format-truncation -Wno-unused-parameter -Wno-format \
           -DGETTEXT_PACKAGE='"astrometria"' -DLOCALEDIR='"share/locale"' \
           -Icore/winstub -I$(WINROOT)/include -include core/sas_compat.h
WGTK     = $$($(WPKG) --cflags gtk+-2.0) -DGLIB_DISABLE_DEPRECATION_WARNINGS
WLIBS    = -L$(WINROOT)/lib -lintl -lz -lgdi32 -lshell32 -lm
WGLIB    = $$($(WPKG) --libs glib-2.0)
WCORE    = $(CORE:%.o=$(WB)/%.o)
WAPP     = $(APPOBJ:%.o=$(WB)/%.o) $(WB)/src/astrometria-rc.o
# las pruebas: las del núcleo (core/tests) y las de la app (tests), con lo de la app que usa cada una
WCORETESTS = core_test centroid_test orbit_test mpcorb_test uncert_test
WAPPTESTS  = report_test plate_test astfield_test
W_report_test   = report.o repcheck.o obsparse.o config.o
W_plate_test    = frame.o platelog.o config.o
W_astfield_test = astfield.o orbreport.o obsparse.o report.o repcheck.o config.o

windows:
	@[ -n "$(WINROOT)" ] && [ -f "$(WINROOT)/lib/pkgconfig/gtk+-2.0.pc" ] || { echo "Falta WINROOT: la pila de \
	observatorium/windows (sh windows/build-deps.sh), por ejemplo WINROOT=…/windows/build/i686/root"; exit 1; }
	@command -v $(WCC) >/dev/null || { echo "Falta $(WCC) (Debian/Ubuntu: apt install gcc-mingw-w64-i686)"; exit 1; }
	$(MAKE) $(WB)/$(APP).exe $(WCORETESTS:%=$(WB)/tests/%.exe) $(WAPPTESTS:%=$(WB)/tests/%.exe) \
	    $(LINGUAS:%=$(WB)/locale/%/LC_MESSAGES/astrometria.mo)

$(WB)/$(APP).exe: $(WCORE) $(WAPP)
	$(WCC) -mwindows -static-libgcc -o $@ $^ $$($(WPKG) --libs gtk+-2.0) $(WLIBS)

$(WCORETESTS:%=$(WB)/tests/%.exe): $(WB)/tests/%.exe: core/tests/%.c $(WCORE)
	@mkdir -p $(dir $@)
	$(WCC) $(WCFLAGS) -static-libgcc -o $@ $^ $(WLIBS)

.SECONDEXPANSION:
$(WAPPTESTS:%=$(WB)/tests/%.exe): $(WB)/tests/%.exe: tests/%.c $(WCORE) $$(addprefix $(WB)/src/,$$(W_$$*))
	@mkdir -p $(dir $@)
	$(WCC) $(WCFLAGS) $(WGTK) -static-libgcc -o $@ $^ $(WGLIB) $(WLIBS)

$(WB)/core/%.o: core/%.c core/*.h
	@mkdir -p $(dir $@)
	$(WCC) $(WCFLAGS) -c -o $@ $<

$(WB)/core/erfa/%.o: core/erfa/%.c core/erfa/erfa_epv00.h
	@mkdir -p $(dir $@)
	$(WCC) $(WCFLAGS) -w -c -o $@ $<

$(WB)/src/%.o: src/%.c src/*.h core/*.h
	@mkdir -p $(dir $@)
	$(WCC) $(WCFLAGS) $(WGTK) -c -o $@ $<

$(WB)/src/astrometria-rc.o: src/astrometria.rc art/icon/astrometria.ico
	@mkdir -p $(dir $@)
	$(WINHOST)-windres -I. -o $@ $<

$(WB)/locale/%/LC_MESSAGES/astrometria.mo: po/%.po
	@mkdir -p $(dir $@)
	msgfmt -c -o $@ $<

clean:
	rm -rf locale $(WB)
	rm -f core/*.o src/*.o $(APP) core/erfa/*.o core/tests/core_test core/tests/centroid_test core/tests/orbit_test core/tests/mpcorb_test core/tests/uncert_test tests/report_test tests/plate_test tests/astfield_test tests/make_series

.PHONY: icon install-icon all check test demo install uninstall clean pot update-po windows
