# sas-bsd.mk — lo que cambia para compilar en FreeBSD (y en NetBSD, OpenBSD y DragonFly) con GNU make (gmake).
# El mismo archivo en todas las apps de escritorio de Sculptor Astro Soft; el original está en observatorium/bsd/.
# En Linux no hace nada: SAS_CPPFLAGS y SAS_LIBS quedan vacías.
#
# En los BSD, gettext (libintl) no viene con el sistema: está en los paquetes, bajo LOCALBASE (/usr/local en
# FreeBSD, OpenBSD y DragonFly; /usr/pkg en NetBSD). El Makefile de la app incluye este archivo y suma
# SAS_CPPFLAGS a todo lo que compila y SAS_LIBS a todo lo que enlaza (el programa, las pruebas y las
# herramientas), también a lo que no usa GTK: el núcleo usa gettext.
#
#   include tools/sas-bsd.mk
#
# LOCALBASE se puede cambiar (gmake LOCALBASE=/opt/local).

SAS_OS  ?= $(shell uname -s 2>/dev/null)
SAS_BSD := $(filter FreeBSD NetBSD OpenBSD DragonFly,$(SAS_OS))

ifneq ($(SAS_BSD),)
LOCALBASE    ?= $(if $(filter NetBSD,$(SAS_OS)),/usr/pkg,/usr/local)
SAS_CPPFLAGS := -I$(LOCALBASE)/include
SAS_LIBS     := -L$(LOCALBASE)/lib -Wl,-rpath,$(LOCALBASE)/lib -lintl
else
SAS_CPPFLAGS :=
SAS_LIBS     :=
endif
