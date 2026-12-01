# Astrographia

**Astrographia** es astrometría de imágenes CCD y órbitas de asteroides y cometas para el escritorio Unix. Es parte de
[Sculptor Astro Soft](https://github.com/sculptor-astro-soft), junto con
[Uranographia](https://github.com/sculptor-astro-soft/uranographia-desktop) (mapas estelares) y Photometria
(procesamiento y fotometría). El nombre viene de la *Carte du Ciel* y del Catálogo Astrográfico, el gran proyecto de
astrometría fotográfica que empezó en 1887.

Está escrito en C con GTK2 y Cairo, sin otras dependencias. Compila tal cual en Slackware 15.0 (GTK 2.24) y en cualquier
Linux o BSD que tenga GTK 2.24. Funciona bien en una PC con 4 GB de RAM.

## Qué hace (versión 0.1)

La versión 0.1 es la base: abre una serie de imágenes, las muestra y mide las estrellas con precisión astrométrica.
La reducción de placa, los catálogos y el reporte al MPC vienen en las versiones siguientes (ver la hoja de ruta).

- **Serie de imágenes FITS** en el panel izquierdo, ordenadas por hora: nombre, hora UT a mitad de la exposición,
  exposición, filtro, cantidad de estrellas y FWHM. Se abren con Ctrl+O, desde la línea de comandos o arrastrándolas a
  la ventana.
- **Lector FITS propio**: BITPIX 8, 16, 32, 64, −32 y −64, con BZERO/BSCALE (16 bits sin signo incluido) y BLANK; HDU
  primaria o primera extensión IMAGE. Desconfía de todo: un archivo truncado o una cabecera rota se rechazan con un
  mensaje, nunca cuelgan el programa.
- **La imagen como hoja sobre la mesa**: zoom con la rueda (alrededor del cursor), arrastrar para moverla, imagen
  completa (0) y 1:1 (1). La fila 1 va abajo, como en DS9; se puede invertir (Y) y espejar este-oeste (X).
- **Niveles**: automático (fondo − 2σ a fondo + 12σ), débil, brillante, mín/máx o manual; transferencia lineal, raíz,
  logarítmica o asinh. Los automáticos se calculan para cada imagen, así la serie se ve pareja al recorrerla.
- **Blink**: espacio y retroceso pasan de imagen manteniendo la vista; B recorre la serie sola.
- **Detección de estrellas** (D, o Ctrl+D para toda la serie):
  - fondo por celdas con recorte sigma, interpolado;
  - umbral sobre la imagen suavizada con una gaussiana parecida a una estrella (filtro adaptado), para no perder
    estrellas débiles;
  - **centroide** por momentos con ventana gaussiana y después **ajuste gaussiano elíptico** (Levenberg-Marquardt),
    con su error formal en x e y; los píxeles saturados quedan fuera del ajuste, así las estrellas saturadas se miden
    con las alas;
  - **FWHM**, flujo en apertura (1,5 FWHM, con fracción exacta de píxel en el borde), fondo local en un anillo y
    **SNR** con la ecuación CCD;
  - marcas: **S** saturada, **B** cerca del borde, **E** alargada, **G** sin ajuste gaussiano;
  - descarta píxeles calientes y rayos cósmicos.
- **Lista de estrellas** a la derecha, ordenable por cualquier columna; un clic en la imagen elige la estrella más
  cercana y la busca en la lista. Con WCS en la cabecera, también muestra AR y Dec.
- **Cabecera** completa de cada imagen.
- **Tres renglones de información** abajo:
  1. x, y, valor del píxel y, si la imagen ya tiene solución, AR y Dec;
  2. la estrella bajo el cursor, medida en el momento: centro, FWHM (en píxeles y segundos de arco), fondo, flujo,
     pico y SNR;
  3. la imagen: tamaño, exposición, filtro, hora a mitad de exposición, escala y estrellas detectadas.
- **WCS** de la cabecera (TAN con CD, CDELT/CROTA2 o PC): coordenadas bajo el cursor y la rosa N-E en la imagen.
- **Exportar** las estrellas a CSV (Ctrl+E) y la vista a PNG.
- **Visión nocturna**: rojo sobre negro en toda la aplicación (V o F12). Aspecto del sistema o clásico Unix (Motif /
  NeXT), igual que Uranographia.
- **Una tecla para cada cosa** (F1 las lista). Las teclas de una letra nunca actúan mientras se escribe en un campo.
- **Memoria limitada**: las imágenes que no se miran se descargan y se vuelven a leer del disco cuando hace falta
  (1 GB por defecto, en Preferencias).

## Compilar e instalar

```sh
make            # necesita gtk+2 (2.24) y pkg-config
make check      # pruebas del núcleo con imágenes sintéticas (no necesita pantalla)
make demo       # una serie sintética de prueba en demo/, con un asteroide
./astrographia demo/*.fits
make install    # en /usr/local; PREFIX=/usr para instalarlo en /usr
```

En Slackware hay un SlackBuild en `slackware/`.

## Línea de comandos

```sh
astrographia imagen1.fits imagen2.fits ...      # abre la ventana con la serie
astrographia --info imagen.fits                  # tamaño, estadística, hora, filtro y WCS
astrographia --detect imagen.fits                # lista de estrellas en la terminal
astrographia --detect --csv estrellas.csv *.fits # tablas CSV (estrellas.csv.1, .2, … con varias imágenes)
```

Opciones de `--detect`: `--sigma K` (umbral, 5), `--minpix N` (5), `--moments` (centroide sin ajuste gaussiano),
`--gain G` (e⁻/ADU si la cabecera no trae EGAIN ni GAIN) y `--mid` (DATE-OBS marca la mitad de la exposición).

## Convenciones

- Las coordenadas de píxel siguen la convención FITS: el centro del primer píxel es (1, 1), igual que en DS9, IRAF y
  MaxIm DL.
- La hora de cada imagen es la **mitad de la exposición** en UTC: DATE-AVG o MJD-AVG si están; si no, DATE-OBS
  (+ TIME-OBS en cabeceras viejas) más la mitad de EXPTIME. Si la cámara escribe DATE-OBS a mitad de la exposición,
  se indica en Preferencias.
- SNR (Merline y Howell 1995): σ² = g·N + n_ap·(1 + n_ap/n_cielo)·(g·σ_cielo)², SNR = g·N/σ, con σ_cielo medido en el
  anillo.

## Hoja de ruta

| Versión | Contenido |
|---|---|
| **0.1** | Serie FITS, visor, niveles, blink, detección y medición de estrellas, cabecera, visión nocturna |
| 0.2 | Estrellas de referencia de Gaia DR3 (VizieR, con caché), corregidas por movimiento propio |
| 0.3 | Reducción de placa: emparejado por triángulos, ajuste lineal, cuadrático o cúbico, residuos, WCS en la cabecera |
| 0.4 | Fotometría contra Gaia, magnitud límite y registro de transparencia |
| 0.5 | Asteroides y cometas conocidos en el campo (MPCORB, CometEls) |
| 0.6 | Objetos móviles: blink alineado, *track & stack*, búsqueda automática |
| 0.7 | Reporte al MPC en ADES (y 80 columnas) |
| 0.8 | Órbitas: Gauss, Väisälä para arcos cortos, corrección diferencial |

## Núcleo común

La carpeta `core/` (FITS, estadística, fondo, detección, medición de estrellas, WCS y tiempos) es C99 con libm, sin
GTK, y se comparte con Photometria. Se prueba sola con `make check`.

## Licencia

GPL versión 3 o posterior. Ver `LICENSE`.
