#!/bin/sh
# Desinstala Astrographia: borra lo que puso «make install» (o el install.sh de la suite) y pregunta si se borran
# también los archivos del usuario.
#
#   ./uninstall.sh                  busca dónde está instalado y pregunta por los archivos del usuario
#   ./uninstall.sh --prefix /opt/sas   otro PREFIX (el mismo que se usó al instalar)
#   ./uninstall.sh --keep-data      solo el programa; los archivos del usuario quedan
#   ./uninstall.sh --purge          el programa y los archivos del usuario, sin preguntar
#   ./uninstall.sh --dry-run        muestra lo que borraría, sin borrar nada
#
# Si el PREFIX no es escribible usa sudo para esa parte; los archivos del usuario se borran siempre como el usuario.
# Solo se borra lo que es de Astrographia. Lo que comparte con otras apps no se toca nunca: el idioma y el perfil del
# observador (~/.config/sculptor-astro-soft/) ni los paquetes de catálogos de Uranographia.
# Copyright (C) 2026 Santiago Roland, Sculptor Astro Soft. GPL v3 o posterior.

set -u
APP=astrographia
NAME=Astrographia
LINGUAS="en fr pt"
ICON_SIZES="16 22 24 32 48 64 128 256"

PREFIX=${PREFIX:-}     # también se puede dar como variable: PREFIX=/opt/sas ./uninstall.sh
DATA=ask          # ask | keep | purge
DRY=0

while [ $# -gt 0 ]; do
    case "$1" in
        --prefix) [ $# -ge 2 ] || { echo "falta el directorio después de --prefix" >&2; exit 2; }; PREFIX=$2; shift ;;
        --prefix=*) PREFIX=${1#--prefix=} ;;
        --keep-data) DATA=keep ;;
        --purge) DATA=purge ;;
        -n|--dry-run) DRY=1 ;;
        -h|--help) sed -n '2,15p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "opción desconocida: $1 (ver --help)" >&2; exit 2 ;;
    esac
    shift
done

# ---------------------------------------------------------------- dónde está instalado
if [ -z "$PREFIX" ]; then
    if p=$(command -v "$APP" 2>/dev/null) && [ -n "$p" ]; then
        PREFIX=$(dirname "$(dirname "$p")")
    else
        PREFIX=/usr/local
    fi
fi
BIN="$PREFIX/bin/$APP"
DATADIR="$PREFIX/share/$APP"
LOCALEDIR="$PREFIX/share/locale"
APPS="$PREFIX/share/applications/$APP.desktop"
HICOLOR="$PREFIX/share/icons/hicolor"

SYSFILES=""
add() { [ -e "$1" ] || [ -L "$1" ] && SYSFILES="$SYSFILES
$1"; }
add "$BIN"
add "$APPS"
add "$DATADIR"
for l in $LINGUAS; do add "$LOCALEDIR/$l/LC_MESSAGES/$APP.mo"; done
for s in $ICON_SIZES; do add "$HICOLOR/${s}x$s/apps/$APP.png"; done
add "$HICOLOR/scalable/apps/$APP.svg"

# ---------------------------------------------------------------- los archivos del usuario
# con sudo, los del que llamó a sudo, no los de root
UHOME=$HOME
if [ "$(id -u)" = 0 ] && [ -n "${SUDO_USER:-}" ] && [ "$SUDO_USER" != root ]; then
    UHOME=$(getent passwd "$SUDO_USER" 2>/dev/null | cut -d: -f6)
    [ -n "$UHOME" ] || UHOME=$(eval echo "~$SUDO_USER")
    XDG_CONFIG_HOME="" XDG_DATA_HOME="" XDG_CACHE_HOME=""
fi
CFG=${XDG_CONFIG_HOME:-$UHOME/.config}
DAT=${XDG_DATA_HOME:-$UHOME/.local/share}
CCH=${XDG_CACHE_HOME:-$UHOME/.cache}

USERFILES=""
uadd() { [ -e "$1" ] && USERFILES="$USERFILES
$1"; }
uadd "$CFG/$APP"         # configuración (astrographia.ini)
uadd "$DAT/$APP"         # ObsCodes del MPC y otros datos bajados
uadd "$CCH/$APP"         # catálogos de VizieR guardados


echo "$NAME instalado en $PREFIX"
if [ -z "$SYSFILES" ]; then
    echo "No se encontró nada de $NAME en $PREFIX (con --prefix se indica otro)."
else
    echo "Se van a borrar:"
    echo "$SYSFILES" | sed '/^$/d; s/^/  /'
fi

# ---------------------------------------------------------------- preguntar
ask() {   # ask "pregunta" → 0 si responde que sí
    if [ ! -t 0 ]; then echo "$1 → no (sin terminal no se pregunta; usar --purge)"; return 1; fi
    printf '%s [s/N] ' "$1"
    read -r r || return 1
    case "$r" in s|S|si|sí|Si|Sí|SI|y|Y|yes) return 0 ;; *) return 1 ;; esac
}

DEL_USER=0
if [ -n "$USERFILES" ]; then
    echo
    echo "Archivos del usuario de $NAME:"
    echo "$USERFILES" | sed '/^$/d; s/^/  /'
    case $DATA in
        purge) DEL_USER=1 ;;
        keep) ;;
        ask) ask "¿Borrar también estos archivos del usuario?" && DEL_USER=1 ;;
    esac
fi
if [ -d "$CFG/sculptor-astro-soft" ]; then
    echo
    echo "Lo que comparte con otras apps queda: $CFG/sculptor-astro-soft (idioma y perfil del observador)."
fi

# ---------------------------------------------------------------- borrar
run() {   # run [sudo] cmd...
    if [ $DRY = 1 ]; then echo "  (no se hace) $*"; else "$@"; fi
}
SUDO=""
if [ -n "$SYSFILES" ]; then
    for d in "$PREFIX/bin" "$PREFIX/share"; do
        if [ -d "$d" ] && [ ! -w "$d" ]; then SUDO=sudo; fi
    done
    if [ -n "$SUDO" ] && [ "$(id -u)" != 0 ]; then
        command -v sudo >/dev/null 2>&1 || { echo "No hay permiso para borrar en $PREFIX y no está sudo: correlo como root." >&2; exit 1; }
        echo
        echo "Para borrar en $PREFIX hace falta sudo."
    else
        SUDO=""
    fi
    echo "$SYSFILES" | sed '/^$/d' | while IFS= read -r f; do run $SUDO rm -rf -- "$f"; done
    # la caché de íconos, igual que al instalar: si existe se rehace
    if [ -f "$HICOLOR/index.theme" ] || [ -f "$HICOLOR/icon-theme.cache" ]; then
        command -v gtk-update-icon-cache >/dev/null 2>&1 && run $SUDO gtk-update-icon-cache -q -f -t "$HICOLOR"
    fi
    command -v update-desktop-database >/dev/null 2>&1 && [ -d "$PREFIX/share/applications" ] && \
        run $SUDO update-desktop-database -q "$PREFIX/share/applications" 2>/dev/null
fi
if [ $DEL_USER = 1 ]; then
    echo "$USERFILES" | sed '/^$/d' | while IFS= read -r f; do run rm -rf -- "$f"; done
fi

echo
if [ $DRY = 1 ]; then echo "Prueba: no se borró nada."
else
    echo "$NAME desinstalado."
    [ $DEL_USER = 0 ] && [ -n "$USERFILES" ] && echo "Los archivos del usuario quedan; se borran con ./uninstall.sh --purge."
fi
exit 0
