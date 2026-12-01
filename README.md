# Astrographia

**Astrographia** es astrometría de imágenes CCD y órbitas de asteroides y cometas para el escritorio Unix. Es parte de
[Sculptor Astro Soft](https://github.com/sculptor-astro-soft), junto con
[Uranographia](https://github.com/sculptor-astro-soft/uranographia-desktop) (mapas estelares) y Photometria
(procesamiento y fotometría). El nombre viene de la *Carte du Ciel* y del Catálogo Astrográfico, el gran proyecto de
astrometría fotográfica que empezó en 1887.

Está escrito en C con GTK2 y Cairo, sin otras dependencias. Compila tal cual en Slackware 15.0 (GTK 2.24) y en cualquier
Linux o BSD que tenga GTK 2.24. Funciona bien en una PC con 4 GB de RAM.

## Qué hace (versión 0.3)

Con la versión 0.2 ya se puede hacer astrometría completa de un objeto móvil: reducir las placas contra Gaia DR3,
alinear y animar la serie, medir el objeto cuadro por cuadro y armar el reporte para el MPC.

### Reducción de placa
- **Catálogo**: Gaia DR3 por VizieR (en línea, con una copia local de cada campo), los paquetes Gaia de Uranographia
  (sin conexión) o una tabla CSV propia. Las posiciones se llevan a la fecha de la imagen con el movimiento propio.
- **Identificación del campo** por triángulos semejantes entre las estrellas detectadas y las del catálogo. Necesita
  el centro aproximado (OBJCTRA/OBJCTDEC de la cabecera, el WCS, o escrito a mano) y la escala (focal y tamaño del píxel,
  de la cabecera o de Preferencias). Acepta cualquier rotación, imágenes espejadas y un error de apuntado de varios minutos.
- **Ajuste de placa de orden 1, 2 o 3** (6, 12 o 20 constantes) con rechazo de las estrellas de referencia con residuo
  mayor que el máximo indicado. El punto de tangencia se lleva al centro de la imagen.
- Pestaña **Referencia** con las estrellas usadas y sus residuos en AR y Dec; en la imagen, el catálogo como cruces
  azules y las estrellas rechazadas con una X roja (C para mostrarlo u ocultarlo).
- **Punto cero fotométrico** contra el catálogo: magnitud de cualquier estrella bajo el cursor y del objeto medido.

### Alinear, animar y medir
- **Alinear la serie** (A) con la imagen del medio (por hora), por las estrellas de cada imagen (la misma rutina de
  emparejado sirve para Photometria). Con la serie alineada, espacio y retroceso pasan de cuadro manteniendo las
  estrellas quietas, y B la anima: el objeto que se mueve salta a la vista. S (o el botón Estrellas) oculta los
  círculos de las estrellas detectadas y C las cruces del catálogo, para ver limpio el movimiento.
- **Medir** (M): un clic sobre el objeto en cada imagen abre una ventana para confirmar la marca antes de guardarla:
  - el objeto de cerca con la apertura y el anillo de cielo, y su **perfil radial** con el ajuste de Moffat;
  - centroide con su error, AR y Dec, magnitud, flujo, SNR, pico, fondo, FWHM y forma;
  - avisos si parece el objeto equivocado: coincide con una **estrella del catálogo**, está **en el mismo lugar en las
    otras imágenes** (no se mueve) o queda **lejos de donde lo ponen las otras mediciones** del mismo objeto (con su
    movimiento en "/min y su dirección);
  - un nombre provisorio (por defecto `objeto#1`; «Otro objeto» da el siguiente).

  Con «Pasar a la siguiente» muestra solo el cuadro siguiente; un clic de nuevo en la misma imagen reemplaza la
  medición. Mayúsculas + clic mide sin entrar al modo. El clic no tiene que ser exacto: busca el objeto más cercano.
- La traza del objeto queda marcada sobre la serie alineada.
- **Reporte al MPC** (Ctrl+M) en 80 columnas (MPC1992) o ADES PSV, con COD, CON, OBS, MEA, TEL y NET tomados de
  Preferencias. Las designaciones se empaquetan solas (596 → 00596, 2010 AB12 → K10A12B).

### Vista
- Panel izquierdo angosto: imagen, hora UT a mitad de exposición y exposición.
- **Histograma de Photometria** a la derecha: manijas de negro y blanco, rueda para hacer zoom en el histograma, botón
  del medio para correrlo, doble clic para todo el rango, gamma, eje logarítmico y niveles **relativos** al fondo de
  cada imagen para animar la serie pareja.

### Configuración
Preferencias tiene una pestaña por tema: **Sitio** (código MPC, coordenadas, observador, medidor, contacto, telescopio),
**Instrumento** (focal, píxel, saturación, tolerancias), **Catálogo**, **Detección** (umbral, píxeles mínimos, FWHM
mínima, apertura), **Reducción** (orden del ajuste, residuo máximo, radio de emparejado) y **Tiempo e informe**.
El botón **Importar de Astrometrica…** lee un archivo `.cfg` de Astrometrica (también `astrographia --import-cfg`).

### Lo de la versión 0.1
Serie de imágenes FITS ordenada por hora, lector FITS propio y desconfiado, visor con niveles y blink, detección de
estrellas con filtro adaptado y centroide por ajuste gaussiano, cabecera, tres renglones de información, visión
nocturna, aspecto clásico Unix y una tecla para cada cosa (F1 las lista).

## Compilar e instalar

```sh
make            # necesita gtk+2 (2.24) y pkg-config
make check      # pruebas del núcleo con imágenes sintéticas (no necesita pantalla)
make demo       # una serie sintética de prueba en demo/, con un asteroide y su catálogo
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
astrographia --solve --refs imagen.fits          # reducción de placa y residuos de las estrellas de referencia
astrographia --import-cfg Astrometrica.cfg       # toma sitio, instrumento y parámetros de Astrometrica
```

Para probar la serie de demostración con su propio catálogo:
`astrographia --solve demo/*.fits --catalog demo/catalogo.csv`, o en la ventana elegir «Tabla CSV propia» en
Preferencias → Catálogo.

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
| 0.1 | Serie FITS, visor, niveles, blink, detección y medición de estrellas, cabecera, visión nocturna |
| 0.2 | Gaia DR3 (VizieR, paquetes de Uranographia o CSV), reducción de placa de orden 1–3, alineado y animación, medición cuadro por cuadro, reporte MPC (80 columnas y ADES), configuración e importación de Astrometrica |
| **0.3** | Histograma de Photometria, panel de serie angosto, alineado en la imagen del medio, botón de círculos, ventana de confirmación de cada marca con perfil radial y avisos |
| 0.4 | Registro de transparencia (.log), magnitud límite, WCS escrito en la cabecera |
| 0.5 | Asteroides y cometas conocidos en el campo (MPCORB, CometEls) |
| 0.6 | Objetos móviles: *track & stack* y búsqueda automática |
| 0.7 | Órbitas: Gauss, Väisälä para arcos cortos, corrección diferencial |

## Núcleo común

La carpeta `core/` (FITS, estadística, fondo, detección, medición de estrellas, WCS, tiempos, catálogos, emparejado
por triángulos y alineado, reducción de placa) es C99 con libm, sin GTK, y se comparte con Photometria. Se prueba sola
con `make check`.

## Licencia

GPL versión 3 o posterior. Ver `LICENSE`.
