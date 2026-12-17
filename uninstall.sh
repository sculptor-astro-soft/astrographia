#!/bin/sh
# uninstall.sh — desinstala ‹Nombre›, una app de Sculptor Observatorium (Sculptor Astro Soft).
# © 2026 Santiago Roland, Sculptor Astro Soft. GNU General Public License, versión 3 o posterior.
#
# Módulo común de la familia: este archivo es IDÉNTICO en todas las apps salvo las dos líneas APP= y NAME= de
# abajo. La copia de referencia está en observatorium/tools/app-uninstall.sh; si se cambia, cambiarlo en todas.
#
# Borra SOLO esta app: el programa, sus datos, las traducciones, la entrada del menú, el ícono y la documentación.
# Después pregunta si se borran también los archivos que generó esta app (observaciones, preferencias, caché).
# Nunca toca lo que comparten todas las apps (~/.config/sculptor-astro-soft: el idioma y el perfil del observador):
# eso se ofrece borrar solo desde el uninstall.sh de la suite, cuando se desinstala la suite entera.
#
#   ./uninstall.sh                  busca dónde está instalada (si no, /usr/local)
#   ./uninstall.sh --prefix DIR     el mismo PREFIX que se usó al instalar
#   ./uninstall.sh --purge          borra también los archivos de esta app, sin preguntar
#   ./uninstall.sh --keep-data      los conserva, sin preguntar (también --keep-user-files)
#   ./uninstall.sh --yes            no pide confirmación para lo instalado
#   ./uninstall.sh --dry-run        muestra lo que borraría, sin borrar nada
#
# Si el PREFIX no se puede escribir, se vuelve a llamar con sudo; los archivos que se borran son los del usuario
# que llamó a sudo, no los de root. `make install` deja una copia en PREFIX/share/‹app›/uninstall.sh.

APP=astrometria
NAME=Astrometria

PREFIX=""
YES=0
DRY=0
DATA=ask          # ask | purge | keep
REEXEC=0

say()   { printf '%s\n' "$*"; }
die()   { printf 'uninstall.sh: %s\n' "$*" >&2; exit 1; }
usage() { sed -n '2,24p' "$0" | sed 's/^# \{0,1\}//'; }

while [ $# -gt 0 ]; do
    case $1 in
        --prefix)            [ $# -ge 2 ] || die "falta el directorio de --prefix"; PREFIX=$2; shift ;;
        --prefix=*)          PREFIX=${1#*=} ;;
        --purge)             DATA=purge ;;
        --keep-data|--keep-user-files) DATA=keep ;;
        -y|--yes)            YES=1 ;;
        -n|--dry-run)        DRY=1 ;;
        --reexec)            REEXEC=1; YES=1 ;;      # interno: la vuelta con sudo
        -h|--help)           usage; exit 0 ;;
        *)                   die "opción desconocida: $1 (ver --help)" ;;
    esac
    shift
done

# Dónde está instalada: si este archivo es la copia de PREFIX/share/‹app›/, ese PREFIX; si no, el del programa que
# está en el PATH; si no, /usr/local.
if [ -z "$PREFIX" ]; then
    here=$(cd "$(dirname "$0")" && pwd)
    case $here in
        */share/$APP) PREFIX=${here%/share/$APP} ;;
        *) b=$(command -v "$APP" 2>/dev/null)
           case $b in */bin/$APP) PREFIX=${b%/bin/$APP} ;; *) PREFIX=/usr/local ;; esac ;;
    esac
fi
PREFIX=${PREFIX%/}
[ -n "$PREFIX" ] || PREFIX=/
S=$PREFIX/share

# El usuario dueño de los archivos: bajo sudo, el que lo llamó (y sin sus variables XDG, que sudo no pasa)
CALLER=${SUDO_USER:-${DOAS_USER:-}}             # sudo, o doas (lo habitual en los BSD)
if [ "$(id -u)" = 0 ] && [ -n "$CALLER" ] && [ "$CALLER" != root ]; then
    UHOME=$(getent passwd "$CALLER" 2>/dev/null | cut -d: -f6)
    [ -n "$UHOME" ] || UHOME=$(eval echo "~$CALLER")
    XDG_DATA_HOME="" XDG_CONFIG_HOME="" XDG_CACHE_HOME=""
else
    UHOME=$HOME
fi
UP=$(printf '%s' "$APP" | tr 'a-z' 'A-Z')
eval "UOVR=\${${UP}_DATA:-}"                     # p. ej. HELIOGRAPHIA_DATA, si la app la acepta
UDATA=${UOVR:-${XDG_DATA_HOME:-$UHOME/.local/share}/$APP}
UCONF=${XDG_CONFIG_HOME:-$UHOME/.config}/$APP
UCACHE=${XDG_CACHE_HOME:-$UHOME/.cache}/$APP
SHARED=${XDG_CONFIG_HOME:-$UHOME/.config}/sculptor-astro-soft

ask() {   # pregunta sí/no; $2 es la respuesta con Enter (y sin terminal)
    if [ ! -t 0 ]; then [ "$2" = s ]; return; fi
    if [ "$2" = s ]; then printf '%s [S/n] ' "$1"; else printf '%s [s/N] ' "$1"; fi
    read -r r || r=""
    [ -z "$r" ] && r=$2
    case $r in s|S|si|sí|Si|Sí|SI|y|Y|yes) return 0 ;; *) return 1 ;; esac
}
rm_path() {
    [ -e "$1" ] || [ -L "$1" ] || return 0
    if [ $DRY = 1 ]; then say "  borraría $1"; return 0; fi
    rm -rf -- "$1" && say "  borrado $1"
}
size() { du -sh "$1" 2>/dev/null | cut -f1; }

# Con un PREFIX en la carpeta personal (--prefix=$HOME/.local), los datos del programa, PREFIX/share/‹app›, están en
# la misma carpeta que los archivos del usuario: si se conservan, esa carpeta no se borra.
same_dir() { [ -d "$1" ] && [ -d "$2" ] && [ "$(cd "$1" && pwd -P)" = "$(cd "$2" && pwd -P)" ]; }

# ---------------------------------------------------------------- lo instalado
INSTALLED=""
add() { if [ -e "$1" ] || [ -L "$1" ]; then INSTALLED="$INSTALLED$1
"; fi; }
add "$PREFIX/bin/$APP"
add "$S/$APP"
add "$S/doc/$APP"
add "$S/applications/$APP.desktop"
for f in "$S"/icons/hicolor/*/apps/"$APP".png "$S"/icons/hicolor/*/apps/"$APP".svg \
         "$S"/locale/*/LC_MESSAGES/"$APP".mo; do
    add "$f"
done

MINE=""
for d in "$UDATA" "$UCONF" "$UCACHE"; do [ -e "$d" ] && MINE="$MINE$d
"; done

if [ -z "$INSTALLED" ] && [ -z "$MINE" ]; then
    say "$NAME no está instalada en $PREFIX (probá con --prefix) y no hay archivos tuyos de $NAME."
    exit 0
fi

if [ $REEXEC = 0 ]; then
    if [ -n "$INSTALLED" ]; then
        [ $DRY = 1 ] && say "Prueba (--dry-run): se muestra lo que se borraría, sin borrar nada."
        say "Se desinstala $NAME de $PREFIX:"
        printf '%s' "$INSTALLED" | grep -v '/icons/hicolor/\|/LC_MESSAGES/' | sed 's/^/  /'
        say "  (y sus íconos y traducciones)"
        if [ $DRY = 0 ] && [ $YES = 0 ] && ! ask "¿Desinstalar $NAME?" s; then
            say "No se borró nada."; exit 1
        fi
    else
        say "$NAME no está instalada en $PREFIX; quedan archivos tuyos."
    fi
    # Los archivos de esta app: se pregunta antes de pedir sudo
    if [ -n "$MINE" ] && [ $DATA = ask ]; then
        say ""
        say "Tus archivos de $NAME (en $UHOME):"
        printf '%s' "$MINE" | while read -r d; do say "  $d  ($(size "$d"))"; done
        if [ $DRY = 1 ]; then DATA=keep
        elif ask "¿Borrarlos también? No se pueden recuperar." n; then DATA=purge
        else DATA=keep; fi
    fi
    [ $DATA = ask ] && DATA=keep
fi

# ---------------------------------------------------------------- permisos
if [ -n "$INSTALLED" ] && [ $DRY = 0 ] && [ "$(id -u)" != 0 ]; then
    need=0
    for p in "$PREFIX/bin" "$S"; do [ -e "$p" ] && [ ! -w "$p" ] && need=1; done
    if [ $need = 1 ]; then
        ROOT=$(command -v sudo >/dev/null 2>&1 && echo sudo || { command -v doas >/dev/null 2>&1 && echo doas; })
        [ -n "$ROOT" ] || die "no hay permiso para escribir en $PREFIX: correlo como root"
        say "Hace falta permiso de administrador para $PREFIX."
        case $DATA in purge) M=--purge ;; *) M=--keep-data ;; esac
        exec $ROOT sh "$0" --reexec --prefix "$PREFIX" $M
    fi
fi

# ---------------------------------------------------------------- borrar
KEEPDATA=0
if [ $DATA != purge ] && same_dir "$S/$APP" "$UDATA"; then KEEPDATA=1; fi
if [ -n "$INSTALLED" ]; then
    say ""
    printf '%s' "$INSTALLED" | while read -r p; do
        if [ "$p" = "$S/$APP" ] && [ $KEEPDATA = 1 ]; then
            say "  queda $p: es también la carpeta de tus archivos (se borra con --purge)"
            continue
        fi
        rm_path "$p"
    done
    # las carpetas vacías que dejó; con un PREFIX del sistema nunca PREFIX, bin ni share
    case $PREFIX in "$UHOME"/*) HOMEPFX=1 ;; *) HOMEPFX=0 ;; esac
    if [ $DRY = 0 ]; then
        for d in "$S"/icons/hicolor/*/apps; do rmdir "$d" "$(dirname "$d")" 2>/dev/null; done
        for d in "$S"/locale/*/LC_MESSAGES; do rmdir "$d" "$(dirname "$d")" 2>/dev/null; done
        rmdir "$S/icons/hicolor" "$S/icons" "$S/locale" "$S/doc" 2>/dev/null
        if [ -f "$S/applications/mimeinfo.cache" ] && [ "$(ls -A "$S/applications")" = mimeinfo.cache ]; then
            rm -f "$S/applications/mimeinfo.cache"
        fi
        rmdir "$S/applications" 2>/dev/null
        [ $HOMEPFX = 1 ] && rmdir "$PREFIX/bin" "$S" "$PREFIX" 2>/dev/null
        # la base de los .desktop se rehace solo si ya existía
        if command -v update-desktop-database >/dev/null 2>&1 && [ -f "$S/applications/mimeinfo.cache" ]; then
            update-desktop-database -q "$S/applications" 2>/dev/null
        fi
        H=$S/icons/hicolor
        if command -v gtk-update-icon-cache >/dev/null 2>&1 && { [ -f "$H/index.theme" ] || [ -f "$H/icon-theme.cache" ]; }; then
            gtk-update-icon-cache -q -f -t "$H" 2>/dev/null
        fi
    fi
fi

if [ $DATA = purge ]; then
    say ""
    rm_path "$UDATA"; rm_path "$UCONF"; rm_path "$UCACHE"
    [ $DRY = 0 ] && rmdir "$(dirname "$UCACHE")" 2>/dev/null
fi

say ""
if [ $DRY = 1 ]; then say "Prueba terminada: no se borró nada."; else say "Listo."; fi
[ $DATA != purge ] && [ -n "$MINE" ] && say "Quedan tus archivos de $NAME (se borran con ./uninstall.sh --purge)."
[ -e "$SHARED" ] && say "Lo compartido con las demás apps ($SHARED: idioma y perfil del observador) no se toca;
se ofrece borrarlo al desinstalar la suite entera (observatorium/uninstall.sh)."
exit 0
