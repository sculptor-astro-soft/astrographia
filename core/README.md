# Sculptor Astro Core

El núcleo en C que comparten las aplicaciones de escritorio de Sculptor Astro Soft: **Astrometria** (antes Astrographia; astrometría y
órbitas) y **Photometria** (procesamiento y fotometría). Es C99 con libm, sin GTK ni otras dependencias, y se usa
como subárbol de git dentro de cada aplicación.

## Qué hace (versión 0.10)

- **FITS** (`fits`, `fitshdr`): lector defensivo (BITPIX 8/16/32/−32/−64, BZERO/BSCALE, extensiones de imagen,
  planos de más), escritura atómica, cambio de la cabecera sin tocar los píxeles y acceso a las tarjetas.
- **Estadística y fondo** (`stats`, `detect`): mediana y recorte sigma, malla de fondo, detección por filtro
  adaptado con rechazo de píxeles calientes y rayos cósmicos.
- **Medición de estrellas** (`psf`): centroide por momentos con ventana gaussiana y ajuste gaussiano elíptico
  **pesado** (cielo + Poisson), con su error formal por la covarianza «sándwich»; apertura con anillo de cielo y SNR
  de Merline y Howell. `profile`: perfil radial con ajuste de Moffat o gaussiano.
- **Coordenadas** (`wcs`): TAN con CD o CDELT/PC/CROTA2 y distorsión SIP; lectura y escritura en la cabecera.
- **Tiempos** (`timeconv`): DATE-OBS y sus variantes, mitad de la exposición, UTC → TT con los segundos
  intercalares.
- **Catálogos y reducción de placa** (`catalog`, `match`, `plate`, `photband`): Gaia DR3 (VizieR), paquetes `.uast`
  de Uranographia y CSV; emparejado por triángulos y alineado; placa de orden 1 a 3 con rechazo; punto cero en la
  banda del filtro desde Gaia G y BP−RP.
- **Seguimiento** (`track`): objetos móviles en una serie y astrometría sobre la traza.
- **Órbitas** (`orbit`, con dos rutinas de ERFA en `erfa/`): Väisälä, Gauss y mínimos cuadrados, integración con
  los planetas, efemérides con su elipse de error.
- **Asteroides conocidos** (`mpcorb`, `sbdb`): MPCORB y astorb a un binario con mmap, búsqueda en un campo,
  incertidumbres U y CEU, y covarianzas de la API del Small-Body Database de JPL.
- **Cabeceras** (`hdrfix`): qué falta, qué está escrito de forma rara y qué se puede deducir del resto.

### Pruebas
`make check` compila y corre las pruebas de `tests/`, todas con datos sintéticos:
- `core_test`: detección, centroides, WCS, placa, alineado, tiempos, traza y cabeceras.
- `centroid_test`: Monte Carlo de los errores formales del centroide.
- `orbit_test`: órbitas de una noche, de varias y de dos oposiciones.
- `mpcorb_test` y `uncert_test`: el catálogo de asteroides y las elipses de incertidumbre.

## Instalar

No se instala solo: va adentro de cada aplicación, en la carpeta `core/` de Astrometria y `core/sac/` de
Photometria. Para compilarlo y probarlo por separado:

```
make            # libsacore.a
make check      # las pruebas
```

Hace falta un compilador de C99 (gcc o clang) y make. Compila en Slackware 15 y en Ubuntu.

## Uso

### Usar el núcleo en una aplicación
Con `git subtree`, el código queda copiado adentro del repositorio de la aplicación. Así un `git clone` o el tarball
de GitHub traen todo y compilan sin pasos extra.

```
# la primera vez
git subtree add --prefix=core/sac https://github.com/sculptor-astro-soft/sculptor-astro-core main --squash
# para traer los arreglos
git subtree pull --prefix=core/sac https://github.com/sculptor-astro-soft/sculptor-astro-core main --squash
```

La aplicación compila con sus propias opciones solo los archivos que usa.

### Traducciones
Los textos para el usuario están en español y marcados con `_()` (ver `gettext.h`). Si se compila con
`-DGETTEXT_PACKAGE='"app"'`, se traducen con el catálogo de la aplicación. Por eso el `xgettext` de cada aplicación
tiene que incluir los `.c` del núcleo.

### Una aplicación con su propia cabecera FITS
`wcs`, `timeconv` y `hdrfix` solo leen y escriben tarjetas, y para eso incluyen únicamente `fitshdr.h`. Una
aplicación que tiene su propio tipo de cabecera, como Photometria con `PmHeader`, puede compilarlos tal cual con:

```
-DSAC_HOST_HEADER='"mi_cabecera.h"'
```

Ese archivo tiene que dar:
- el tipo `Header`;
- la macro `HDR_CARD(h, i)`;
- las funciones `hdr_find`, `hdr_get_str`, `hdr_get_double`, `hdr_get_int`, `hdr_set_str`, `hdr_set_double`,
  `hdr_set_int`, `hdr_add_history` y `hdr_append_raw`, con las firmas de `fitshdr.h`. Pueden ser funciones o macros.

`plate` usa solo la estructura `Star` de `star.h`, sin ninguna dependencia de la lectura de imágenes. `catalog`,
`match` y `photband` no dependen de nada.

### Windows
`sas_compat.{h,c}` junta lo que cambia entre Linux y Windows (7 en adelante). En Linux no cambia nada. Para
Windows, la aplicación compila con MinGW-w64 y `-include core/sas_compat.h -Icore/winstub`: así las funciones de
POSIX toman rutas en UTF-8 y abren en binario, `mmap` cae en leer el archivo entero, y el resto del núcleo queda
igual. `catalog` baja de VizieR con `sas_run` (fork/exec o CreateProcess) y `mpcorb` descomprime con
`sas_gunzip_open` (gzip o zlib, que en Windows hay que enlazar con `-lz`). Es el mismo archivo que usan todas las
apps de escritorio de Sculptor Astro Soft; la pila de GTK y el zip están en
[observatorium/windows](https://github.com/sculptor-astro-soft/observatorium/tree/main/windows).

### Los arreglos van al núcleo
Un arreglo en el núcleo se hace en este repositorio, o en la aplicación seguido de `git subtree push`, y después
cada aplicación lo trae con `git subtree pull`. Si se edita la copia de una sola aplicación sin subirla, las dos
copias se separan.

## Datos y archivos

El núcleo no guarda nada por su cuenta. Las rutas de los catálogos, de las órbitas y de los cachés las decide cada
aplicación. Las pruebas escriben archivos temporales en `/tmp`.

## Créditos

- Dos rutinas de [ERFA](https://github.com/liberfa/erfa) (la Tierra y los planetas), en `erfa/`, con su licencia
  BSD (`erfa/LICENSE`).
- Órbitas de los asteroides:
  - el **MPCORB** y el **NEA.txt** del [Minor Planet Center](https://minorplanetcenter.net/iau/MPCORB.html) (IAU);
  - el **astorb** del [Observatorio Lowell](https://asteroid.lowell.edu/astorb/);
  - las covarianzas, de la [API del Small-Body Database](https://ssd-api.jpl.nasa.gov/doc/sbdb.html) de JPL (NASA).
- El parámetro U sigue la
  [definición del MPC](https://docs.minorplanetcenter.net/mpc-ops-docs/orbits/uncertainty-parameter/), y la CEU, a
  Muinonen y Bowell (1993).
- Colores de Gaia: polinomios BP−RP de la documentación de Gaia DR3, §5.5.1.
- Cabeceras:
  - precesión y Sol de Meeus (*Astronomical Algorithms*);
  - masa de aire de Hardie (1962) y de Kasten y Young (1989);
  - palabras clave de FITS 4.0, de SBFITSEXT (SBIG, MaxIm DL) y de NOAO/IRAF.
- SNR de Merline y Howell (1995).

## Autor

**MSc. Santiago Roland**, astrónomo, [Sculptor Astro Soft](https://sculptor-astro.net).

Para el desarrollo de este código se utilizó la asistencia de herramientas de inteligencia artificial.

## Licencia

GNU General Public License, versión 3 o posterior (ver [`LICENSE`](LICENSE)). © 2026 Santiago Roland, Sculptor Astro Soft.
Las rutinas de `erfa/` tienen su propia licencia BSD.
