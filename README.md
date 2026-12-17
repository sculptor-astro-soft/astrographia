# Astrometria

<img src="docs/banner.png" alt="Astrometria: la pantalla con la que arranca" width="600">

*Astrometry of small Solar System bodies, plate solving and preliminary orbits*

**Astrometria** es astrometría de imágenes CCD y órbitas de asteroides y cometas, para el escritorio (GNU/Linux, BSD y
Windows): reduce la placa, mide las posiciones, arma el reporte al Minor Planet Center y calcula órbitas. El nombre es
el de la disciplina en latín, como Photometria y Uranographia en la misma familia. Hasta la 0.10 se llamaba
Astrographia.

Es parte de la suite [Sculptor Observatorium](https://github.com/sculptor-astro-soft/observatorium) de Sculptor Astro
Soft, que reúne los programas de escritorio. Está escrita en C con GTK2 y Cairo, sin otras dependencias, y funciona
bien en una PC con 4 GB de RAM.

**Página oficial:** [sculptor-astro.net/escritorio/astrometria.html](https://sculptor-astro.net/escritorio/astrometria.html)

## Qué hace (versión 0.10)

Se puede hacer la astrometría completa de un objeto móvil: reducir las placas contra Gaia DR3, alinear y animar la
serie, medir el objeto cuadro por cuadro y armar el reporte para el MPC. Desde la 0.4 también calcula la órbita: una
provisoria de Väisälä con una sola noche, para volver a encontrar el objeto, y una ajustada por mínimos cuadrados con
varias noches, a partir de las mediciones o de reportes al MPC sin abrir ninguna imagen. Desde la 0.10 muestra los
asteroides conocidos del campo con la dirección de su movimiento, identifica lo medido y guarda las órbitas propias
para verlas sobre las imágenes de las noches siguientes.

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

### Solución de placa antes que nada (desde la 0.10)
Toda medición, reducción y comparación (medir el objeto, seguirlo, el reporte, los asteroides conocidos, las elipses,
identificar, las órbitas propias y la posición prevista de la ventana Órbita) se hace **sobre imágenes con solución
de placa**: constantes ajustadas contra el catálogo, con sus estrellas de referencia y sus residuos.

- Cuenta como solución de placa la de **Astrometria** (con sus estrellas de referencia y el rms en la cabecera) y
  la de **cualquier otro programa** que la haya resuelto contra un catálogo y lo diga en la cabecera:
  astrometry.net, ASTAP, PinPoint (MaxIm), PixInsight (ImageSolver), Siril, SCAMP, PlateSolve, Astrometrica, o
  cualquiera que marque `PLTSOLVD = T`, o que traiga términos de distorsión (SIP, TPV) o las constantes de placa del
  DSS. La línea de información dice de quién es («placa: de ASTAP, orden 1 (la cabecera no trae sus estrellas de
  referencia ni el rms)»). Una distorsión que Astrometria no lee (TPV, SIP de orden mayor que 3) obliga a reducir.
- Un **WCS solo**, sin ninguna señal de haberse resuelto (el que escriben algunas cámaras o programas de adquisición
  con el apuntado de la montura), dice hacia dónde apunta la imagen pero no es una placa: se usa como punto de partida
  de la reducción (el centro y, si Preferencias no tiene la focal o el píxel, la escala). La línea de información lo
  dice («placa: sin reducir (el WCS de la cabecera no trae constantes de placa: R)»), y al pedir los asteroides o la
  identificación se ofrece **reducir la serie**.
- Al reducir una imagen que traía un WCS solo, **el WCS de la cabecera se reemplaza siempre** por el de la placa
  reducida (aunque esté apagado guardar el WCS en Preferencias), con PLTSOLVD, las constantes, el rms, el punto cero y
  una línea HISTORY que dice que reemplazó al anterior. Si traía la placa de otro programa y se reduce de nuevo con
  Astrometria, el WCS se escribe según Preferencias, como siempre.
- Si la imagen **no dice a dónde apunta** (ni WCS, ni OBJCTRA/OBJCTDEC ni RA/DEC), se pide el centro aproximado antes
  de reducir, también al reducir toda la serie.
- Las imágenes **sin calibrar** (sin dark y bias, u overscan, y flat según la cabecera) deberían calibrarse primero con
  **Photometria** (Calibración → Calibrar imágenes). Al reducirlas, Astrometria avisa y ofrece **Abrir en
  Photometria** (si está instalada) o **Reducir igual**; la respuesta vale para toda la serie. Por línea de comandos,
  `--solve` no reduce una imagen sin calibrar salvo con `--uncalibrated`.
- `--asteroids` solo trabaja sobre imágenes reducidas (`--solve --wcs` antes).

### Fotometría por banda
- La banda sale del **filtro de cada imagen** (FILTER): V, R, I, B, g′, r′, i′, y los rojo/verde/azul de un juego
  RGB como R, V y B aproximadas. Las imágenes **sin filtro** (clear, luminancia) se reducen en la banda elegida en
  Preferencias: G de Gaia por defecto, o R o V (la importación de Astrometrica toma su «Color»). También se puede
  forzar una banda para todas.
- Con Gaia DR3 por VizieR (o un CSV con BPmag y RPmag) la magnitud de cada estrella de referencia se pasa de G a la
  banda del filtro con los polinomios en BP−RP de la documentación de Gaia DR3 (§5.5.1), dentro de su rango de color.
  Los paquetes de Uranographia traen solo V: con ellos las magnitudes quedan en V y se avisa.
- El punto cero usa las estrellas de **color parecido al del Sol** (0.55 ≤ BP−RP ≤ 1.20), como un asteroide, cuando
  hay al menos 5; así el color de la estrella casi no pesa en una imagen sin filtro.
- Al abrir la serie dice en qué banda va la fotometría. Si **mezcla filtros**, pregunta: abrir solo las del filtro
  mayoritario, o abrir todas igual (cada medición lleva su banda en el reporte; a veces no queda otra antes que perder
  la observación). Al marcar el objeto avisa si sus mediciones quedan en bandas distintas.
- La banda queda en el registro (con BP−RP y la magnitud de cada estrella de referencia en esa banda), en la
  cabecera (ASTGBAND) y en el reporte.

### Registro y WCS
- Cada reducción se agrega a **`astrometria.log`**, en la carpeta de las imágenes, como el registro de Astrometrica:
  imagen, hora, sitio, escala, centro, catálogo, rms, punto cero, las **constantes de placa** de cada término y **todas
  las estrellas detectadas** con su posición ajustada, magnitud, SNR y FWHM, marcadas como de referencia usada (R),
  rechazada (X) o saturada (S); las de referencia llevan la posición del catálogo y los residuos en AR y Dec.
- La placa se **guarda en la cabecera de cada imagen como WCS** (TAN, o TAN-SIP para los órdenes 2 y 3), legible por
  DS9, astropy o Aladin, con PLTSOLVD y el rms. Los datos de la imagen no se tocan.
- Al abrir imágenes que ya tienen una solución de placa (la de Astrometria o la de otro programa, ver arriba),
  quedan reducidas sin hacer nada, y la serie **se alinea por las placas**, sin detectar ni emparejar estrellas. Un
  WCS solo, sin señal de haberse resuelto, no cuenta: hay que reducir.
- Las dos cosas se pueden apagar en Preferencias → Reducción (salvo el reemplazo de un WCS solo, sin constantes de
  placa, que se hace siempre).

### Órbitas (Ctrl+B)
- **Una noche: órbita provisoria de Väisälä.** Con dos o más posiciones de la misma noche supone que el objeto está en
  el perihelio a mitad del arco con órbita circular (el criterio clásico para un objeto nuevo del cinturón principal;
  si el movimiento es demasiado rápido para una circular, prueba excentricidades mayores). Da elementos indicativos y
  **efemérides con un radio de búsqueda** para las noches siguientes: el que abarcan las variantes de Väisälä
  (e de 0 a 0.3, en perihelio y en afelio) junto con el error del movimiento medido.
- **Varias noches: mínimos cuadrados.** Arranca con el método de Gauss (tres posiciones de noches distintas) y con
  Väisälä, y corrige los seis elementos por Levenberg-Marquardt, rechazando las posiciones a más de 3σ. Con arcos de más
  de dos semanas integra el movimiento con **las perturbaciones de los ocho planetas**. Da los elementos osculantes
  (eclíptica J2000) con su incertidumbre, H (sistema HG), los residuos O−C de cada posición y efemérides con su elipse
  de incertidumbre de 3σ.
- **Fuentes**: las mediciones de la sesión y **reportes al MPC** en 80 columnas o ADES PSV, de una o de varias noches,
  propios o de otros observatorios; no hace falta abrir imágenes. Las designaciones se desempaquetan solas.
- En las imágenes reducidas, la órbita **marca dónde debería estar el objeto** y el círculo de búsqueda.
- Los observatorios ajenos salen de la lista de códigos del MPC (`ObsCodes.html`, que se baja una vez con un botón);
  el propio, de las coordenadas de Preferencias. La Tierra viene de ERFA (`eraEpv00`) y los planetas de `eraPlan94`.

### Seguir el objeto (F) y astrometría sobre la traza (T)
- **Seguir:** se marca el objeto en una imagen (M y clic, en la que mejor se vea) y **F** lo busca y lo mide en el
  resto de la serie.
  - Con dos marcas, o con la traza de una sola imagen, el movimiento sale de ellas.
  - Con una sola marca de un objeto puntual, lo busca entre las detecciones que no están quietas en las demás
    imágenes: cada una propone una velocidad, y gana la que explica más imágenes.
  - Va de las imágenes más cercanas en el tiempo a las más lejanas y corrige el movimiento con cada una que
    encuentra.
  - Antes de agregar muestra la lista: cuánto se aparta cada medición de donde debería estar, su SNR y su magnitud.
  - Si a la serie le faltan placas, ofrece reducirla primero.
- **Astrometría sobre la traza** (para NEA rápidos que salen como trazos):
  - Con T se arrastra del comienzo al final de la traza.
  - Se ajusta un segmento convolucionado con la estrella (largo, ángulo, ancho, extremos), y no hace falta
    dibujarlo exacto.
  - Suponiendo movimiento uniforme, los extremos son el comienzo y el final de la exposición (DATE-OBS y
    EXPTIME), y la traza se divide en puntos equiespaciados separados lo más cerca posible de 2, 3 o 4 FWHM
    (a elegir).
  - Cada punto da una posición con su hora y su error, que sale de la covarianza del ajuste: los extremos son
    menos precisos que el centro.
  - El sentido se toma del movimiento medido en otras imágenes o de cómo se dibujó, y se puede invertir.
  - Con F, una traza se sigue en toda la serie y cada imagen se mide de la misma manera.
- Si se vuelve a reducir una placa, las mediciones hechas en esa imagen se recalculan solas (posición, error y
  magnitud).

### Alinear, animar y medir
- **Blink** con velocidad 1×, 2×, 5× o 10× (selector junto al botón, o Imagen → Velocidad del blink); 1× es el
  intervalo de Preferencias y el cambio vale al instante, aun con el blink andando.
- Al abrir la serie avisa, arriba de la imagen, si **no están calibradas** según la cabecera (CALSTAT de MaxIm,
  ZEROCOR/DARKCOR/FLATCOR y OVERSCAN de IRAF, el historial de PixInsight o Siril) o si les falta el flat o el dark (el
  overscan cuenta como bias); la línea de información de cada imagen lo repite y `--info` también. Antes de reducir
  la placa vuelve a avisar y ofrece calibrarlas con Photometria.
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
- **Reporte al MPC** (Ctrl+M) en 80 columnas (MPC1992) o ADES PSV, con la cabecera tomada de Preferencias → Reporte.
  Las designaciones se empaquetan solas (596 → 00596, 2010 AB12 → K10A12B).

### Controles antes de mandar el reporte
La ventana del reporte tiene dos pestañas: **Verificación** y **Reporte** (el texto, editable). Cada noche de cada
objeto se revisa antes de mandarlo, para que el MPC no lo rebote:

- **Movimiento uniforme**: las posiciones se ajustan con una recta en el plano tangente (con una parábola si la serie
  dura más de tres horas y hay cinco o más), pesada con el error de cada posición. Para cada una se mira cuánto se
  aparta del ajuste hecho *sin ella*: un **salto** (otro objeto, una estrella pegada, un clic corrido) es un error y
  esa posición empieza destildada; un desvío mayor que su error es un aviso.
- **Velocidad**: la de cada tramo contra la del ajuste; un objeto que casi no se movió (¿una estrella fija?) o que va
  a más de 2′/min también se avisa.
- **Horas repetidas** (la misma imagen medida dos veces), **una sola posición** en la noche (error), solo dos (aviso:
  con tres se comprueba el movimiento), fechas posteriores a hoy.
- **Magnitud** que se aparta más de 1 mag de la mediana, bandas mezcladas o que el MPC no acepta, errores de posición
  de más de 2″.
- **Cabecera**: código de observatorio válido (y no 500), contacto, correo, observadores, medidores y telescopio.

La lista muestra para cada posición su O−C respecto del movimiento uniforme y la velocidad del tramo; con la casilla
**Incluir** se saca o se vuelve a poner una posición y los controles y el texto se rehacen al instante. Si quedan
errores, al guardar pide confirmación.

### Error del centroide (desde la 0.10)
El ajuste gaussiano que da la posición está **pesado**: cada píxel cuenta según su ruido, el del cielo (medido en el
anillo, ya trae el ruido de lectura y la corriente oscura) más el de Poisson de la estrella, tomado del modelo y con
la ganancia de la cabecera (`EGAIN` o `GAIN`). Así el centro de la estrella, donde está la información de la
posición, pesa lo que tiene que pesar.

El error se calcula con la covarianza «sándwich», que sigue siendo correcta aunque la estrella no sea una gaussiana
(alas de Moffat, seeing, guiado). En una simulación de Monte Carlo, `core/tests/centroid_test`, con estrellas
gaussianas y de Moffat de SNR 5 a 400, la dispersión real de la posición queda entre 0.96 y 1.12 veces el error
informado. Antes, sin pesos, las estrellas gaussianas brillantes daban un error hasta 2 veces optimista, y las de
Moffat hasta 2 veces pesimista. Este error, sumado en cuadratura con el rms de la placa, es el `rmsRA`/`rmsDec`
del reporte ADES y el que usan los controles de saltos.

Si la cabecera no trae la ganancia, se usa la de Preferencias → Detección (1 e⁻/ADU si no se cambió). Para las
estrellas brillantes el error queda bien solo si la ganancia es la verdadera; para las débiles manda el cielo, que se
mide en la imagen.

### Sanear las cabeceras (desde la 0.9)
Cada programa de captura escribe la cabecera FITS a su manera, y a muchas les falta algo que otro programa necesita.
**Imagen → Sanear las cabeceras…** revisa las cabeceras de toda la serie y propone qué **agregar** (lo que falta y se puede deducir), qué
**corregir** (lo que está en una forma vieja o rota) y qué **avisos** revisar a mano (lo que no se arregla solo). Al
abrir la serie, la línea de estado dice si hay algo para completar.

- **Fecha y hora**: DATE-OBS en la forma de la norma (`2010-12-14T07:01:58`), armada desde la fecha vieja `DD/MM/AA`,
  desde la fecha sola más TIME-OBS/UT/UTSTART, o desde DATE-BEG, DATE-AVG, MJD-OBS o JD; y a partir de ella **UT**,
  **JD** y **MJD-OBS** (comienzo), **DATE-AVG** (mitad de la exposición) y **TIMESYS**. EXPTIME desde EXPOSURE,
  XPOSURE o ITIME.
- **Sitio**: SITELAT, SITELONG (este positiva) y SITEELEV desde OBSGEO-B/L/H, LAT-OBS/LONG-OBS, LATITUDE/LONGITUD
  (la longitud de NOAO, positiva al oeste, se reconoce con el sitio de Preferencias) o desde Preferencias. Si MaxIm
  dejó el sitio en 0, se corrige también AIRMASS.
- **Coordenadas**: OBJCTRA/OBJCTDEC (las de Astrometrica y MaxIm) y RA/DEC en grados (N.I.N.A., Siril, ASTAP), una
  desde la otra o desde el centro del WCS. EQUINOX desde EPOCH.
- **Con hora, sitio y coordenadas**: altura y acimut del centro (OBJCTALT, OBJCTAZ), ángulo horario (OBJCTHA),
  tiempo sidéreo (LST), **masa de aire** (AIRMASS, Hardie) y **JD-HELIO**, todo a mitad de la exposición.
  Comparado con astropy: altura y acimut a menos de 0.01°, tiempo sidéreo a menos de 1 s, JD heliocéntrico a 0.05 s.
- **Cámara y telescopio**: XBINNING (BINX, CCDSUM), XPIXSZ (PIXSIZE1), EGAIN (GAIN cuando está en e⁻/ADU, o
  Preferencias), CCD-TEMP (CCD_TEMP, CCDTEMP…), FOCALLEN y APTDIA (en mm; si vienen en metros se corrigen),
  INSTRUME, FILTER (FILTNAM, FILTER1…), IMAGETYP (OBSTYPE, FRAMETYP), OBSERVER y TELESCOP vacíos desde Preferencias.
- **Formato**: números escritos entre comillas o con coma decimal (`'60,0'`) pasan a número.
- **Avisos**: palabras repetidas con valores distintos, fechas futuras o de antes de 1995, el campo bajo el
  horizonte (casi siempre una hora local en lugar de UT, o la longitud con el signo cambiado), AIRMASS u OBJCTALT
  que no coinciden con el cálculo, GAIN que es un ajuste de la cámara y no e⁻/ADU, OBJECT vacío, sin EQUINOX…

La lista agrupa cada cambio por palabra clave, con las imágenes adentro, para tildar o destildar todo junto o
imagen por imagen. Al escribir, **solo se reescribe la cabecera** (los píxeles quedan iguales byte por byte, por un
archivo temporal), cada palabra lleva `[Astrometria]` al final del comentario si entra, y una línea HISTORY dice de
dónde salió: `HISTORY Astrometria 0.9 2026-12-04: AIRMASS added from OBJCTRA, OBJCTDEC, SITELAT, SITELONG, DATE-OBS`.
Opcionalmente guarda antes una copia `.bak` de cada archivo.

### Asteroides conocidos en el campo (desde la 0.10)
**Imagen → Asteroides → Mostrar asteroides en la región** (tecla **K**, o el botón de la barra) marca sobre la imagen
todos los asteroides conocidos que caen en el campo, cada uno con una **flecha hacia donde se mueve** (lo que recorre
en la duración de la serie, o en los minutos que se elijan) y su nombre y magnitud V. El color dice la familia: NEA,
cruza Marte, cinturón principal, Hungaria, Hilda, troyano, centauro, transneptuniano. Al lado del botón, un **deslizador de
magnitud límite** (de V 10 a 23) muestra más o menos cuerpos. La pestaña **Asteroides** los lista con V, velocidad en
″/min, ángulo de posición del movimiento y familia; con doble clic se centra la imagen en el asteroide.

Las órbitas salen de un catálogo completo, a elegir en **Imagen → Asteroides → Órbitas de asteroides…**:
- **MPCORB** del Minor Planet Center: todos los asteroides numerados y sin numerar, de todas las familias (unos 90 MB comprimido).
- **NEA.txt** del MPC: solo los NEAs, unos 8 MB, para quien sigue objetos cercanos.
- **astorb** del Observatorio Lowell: todos los asteroides, con su propia determinación de las órbitas.

Se descarga en segundo plano: arriba a la derecha, al lado del menú, una **barrita de avance chica** muestra la
descarga y después la preparación, y termina con un ✓ (o una ✗ si algo falló; el detalle está en el globo de ayuda,
y con clic derecho se cancela). Al iniciar, si las órbitas tienen más de 30 días (se cambia; 0 = no preguntar),
**pregunta si se quieren actualizar**. También se puede importar un archivo ya descargado, comprimido o no.

El catálogo se convierte una vez a un archivo propio de registros fijos que se recorre en menos de un segundo. La
búsqueda va en dos pasos: primero el movimiento de dos cuerpos desde la época de los elementos para el millón y medio
de órbitas, con un margen que crece con el tiempo a la época; después, para los que caen cerca, la integración numérica
con los ocho planetas hasta la hora de la imagen, el tiempo de luz desde el observatorio de Preferencias, la magnitud
con H y G, y la velocidad y la dirección del movimiento. Comparado con JPL Horizons: (596) Scheila a 5 meses de la
época, 0.1″; la misma 16 años antes, 0.5″; (433) Eros a 0.18 ua de la Tierra 14 años antes, 5.6″, con V, velocidad y
ángulo de posición iguales a los de Horizons. Para imágenes de años antes de la época conviene un catálogo de una época
cercana: la línea de estado avisa si pueden faltar algunos.

### Identificar los objetos medidos (desde la 0.10)
**Imagen → Asteroides → Identificar los objetos medidos…** (tecla **I**) compara cada objeto medido con los asteroides
conocidos y con las órbitas propias: la **diferencia de posición** en la hora de cada medición, la **velocidad** y la
**dirección** del movimiento medido (con dos posiciones o más) y el **brillo**. Las tolerancias salen del error de las
mediciones y de lo bien que se conoce cada órbita (un asteroide numerado, uno de una sola oposición, una órbita propia
con su radio de búsqueda). El resultado es **✓ coincide**, **posible** o **no**, con los números de cada comparación;
**Usar esa designación** pone el número o la designación provisoria en todas las mediciones del objeto, listas para el
reporte al MPC.

### Órbitas propias sobre la imagen (desde la 0.10)
Una órbita preliminar de Väisälä o de mínimos cuadrados, calculada la noche anterior en la ventana **Órbita**, se guarda
con **Guardar como…** en la carpeta de órbitas de Astrometria (`~/.local/share/astrometria/orbitas/`), con un nombre
que dice qué es: el objeto, la fecha de las observaciones, cuántas son, el arco y el método, por ejemplo
`objeto1_2026-12-05_7obs_arco2.3h_vaisala.agorb` o `X0001_2026-12-04_a_2026-12-05_12obs_arco1.1d_minimos-cuadrados.agorb`.
El archivo es el informe de la órbita para leer, más un bloque que Astrometria vuelve a leer: el vector de estado, la
covarianza y las observaciones.

Con la casilla **Mostrarla sobre las imágenes** (o con **Cargar una órbita propia…**) se dibuja junto con los asteroides
del MPCORB o del astorb, en otro color y con su **elipse de incertidumbre**: la de la covarianza del ajuste por mínimos
cuadrados o, en una órbita de Väisälä de una sola noche, la de la familia de órbitas de Väisälä (excentricidad de 0 a
0,3, en el perihelio y en el afelio) más el error del movimiento medido, escalada para que su 3σ contenga a toda la
familia. La misma elipse se dibuja en la posición prevista de la ventana **Órbita** sobre las imágenes de la noche
siguiente, y la tabla de efemérides la da para cada fecha (ejes y ángulo de posición, a 3σ). Al cargarla, un **aviso** dice que es
una órbita preliminar, con cuántas observaciones y qué arco, **cuántos días sigue sirviendo** (hasta que la
incertidumbre de la posición pasa de 30′: el abanico de Väisälä o 3σ de la covarianza) y cuántos días pasaron desde la
última observación hasta las imágenes abiertas; si pasaron más, advierte que ya no es confiable. La lista de órbitas
propias de **Órbitas de asteroides…** muestra cuáles están vencidas.

### Elipses de incertidumbre (desde la 0.10)
**Imagen → Asteroides → Elipses de incertidumbre** (o las casillas **U**, **CEU** y **Cov.** debajo de la lista de la
pestaña Asteroides) dibuja cuánto puede apartarse cada asteroide conocido de su lugar calculado. Hay tres maneras, y
se pueden ver solas o **superpuestas**, cada una con su trazo, a 1σ o a 3σ:

- **Del MPCORB (U)**, a trazos. El MPC resume cada órbita con el parámetro U (0 a 9): la deriva en longitud a lo
  largo de la órbita, en segundos de arco por década (`U = INT(ln RUNOFF / CONS) + 1`, `CONS = ln(648000)/9`). Se
  toma el medio de la clase de U, se lleva desde la fecha de la última observación hasta la de la imagen y se pasa al
  cielo con la geometría del momento, a lo largo de la dirección de la órbita; de ancho, el rms del ajuste o un
  vigésimo del largo. Es una **estimación**: U es entero y cada clase abarca un factor 4,4, y el MPC advierte que no
  predice bien el movimiento futuro de los NEOs.
- **Del astorb (CEU)**, punteada. El astorb del Observatorio Lowell trae la incertidumbre de efemérides actual (CEU,
  1σ en el cielo, en ″), su ritmo de cambio (″/día) y su fecha: la elipse mide CEU + ritmo × días hasta la imagen, a
  lo largo de la órbita. Es significativa para los del cinturón principal con varias oposiciones; para los NEAs, menos.
- **De la covarianza (JPL)**, continua. La única con su forma y orientación verdaderas: se pide la órbita con su
  covarianza a la API del Small-Body Database de JPL (`sbdb.api` con `cov=mat`), **objeto por objeto** (tecla **J**
  o el botón **JPL** para el elegido, o **Pedir la covarianza a JPL de todos los del campo**, de a uno y hasta 100,
  como pide JPL). La covarianza de los elementos (e, q, tp, nodo, perihelio, i) se lleva hasta la hora de la imagen
  integrando con los ocho planetas y diferencias numéricas (13 integraciones). Si el lugar nominal de JPL no coincide
  con el del catálogo, la elipse se centra en el de JPL, marcado con una cruz. Las respuestas se guardan un mes.

Como el MPCORB trae U y el astorb la CEU, para ver las dos a la vez se descarga también la otra fuente desde
**Órbitas de asteroides…**: de ella se guardan solo las incertidumbres (`asteroids-unc.bin`), y se buscan por la
designación empaquetada de cada asteroide del campo. Debajo de la lista, el asteroide elegido muestra los ejes y el
ángulo de posición de cada elipse. Una elipse más chica que unos píxeles de pantalla se dibuja como una rayita en la
dirección de su eje mayor, para que se vea.

Las tres elipses de un asteroide del catálogo tienen el eje mayor **a lo largo de la órbita**: un error en el
elemento que más cuesta, el tiempo, adelanta o atrasa al asteroide sobre su órbita, y en el cielo eso es la dirección
de su velocidad heliocéntrica proyectada. No es la flecha del movimiento aparente, que suma el movimiento de la
Tierra: cerca de un punto estacionario las dos direcciones pueden diferir mucho. La elipse de una órbita propia de
pocas noches es de otra naturaleza: lo que no se conoce es sobre todo la distancia, y las órbitas posibles se abren
cerca de la dirección del movimiento aparente. Por eso, para el mismo objeto, la elipse del catálogo y la de una
órbita propia de una noche pueden quedar casi perpendiculares. **Identificar** usa la mejor que haya (covarianza, CEU, U) como tolerancia en
posición.

Verificado: la elipse lineal de la covarianza coincide con la de 400 clones sacados de la misma covarianza (eje mayor
3 % más grande, la misma orientación); la del ajuste propio contiene a la posición verdadera a 0,7σ tres días después,
y la de Väisälä a 2,2σ al día siguiente.

### Orientación de la vista (desde la 0.10)
Para sistemas ópticos con un número impar de espejos (un newtoniano con diagonal, un refractor con prisma) o cámaras
montadas en cualquier ángulo, la vista se puede **espejar** este-oeste (**X**) o arriba-abajo (**Y**) y **girar 90°**
en sentido horario (**]**) o antihorario (**[**), desde el menú Ver o la barra. **Norte arriba, este a la izquierda**
(**N**) elige sola, con la placa o el WCS, cuál de las ocho orientaciones deja el cielo como en una carta; **Orientación
del archivo** vuelve a la de siempre (fila 1 abajo, como en DS9). La orientación vale para **todas las imágenes de la
serie** a la vez, alineadas o no, y se recuerda para la próxima sesión.

**Solo cambia la vista**: los píxeles, la cabecera, el WCS y la placa quedan como en el archivo, y todas las
coordenadas (las de la línea de información, las mediciones, el reporte, el registro y el WCS que se escribe) siguen
en los píxeles del archivo. Por eso no hay ningún choque con el WCS: la rosa N-E, los asteroides, las flechas del
movimiento y las marcas se dibujan transformando cada punto del archivo a la pantalla, y giran con la imagen. La
reducción de placa ya reconoce sola una imagen espejada (lo dice el registro: «espejada»), así que espejar la vista no
hace falta para reducir; es solo para mirar el campo como se lo ve en el ocular o en la carta.

### Vista
- Panel izquierdo angosto: imagen, hora UT a mitad de exposición y exposición.
- **Histograma de Photometria** a la derecha: manijas de negro y blanco, rueda para hacer zoom en el histograma, botón
  del medio para correrlo, doble clic para todo el rango, gamma, eje logarítmico y niveles **relativos** al fondo de
  cada imagen para animar la serie pareja.

### Configuración
Preferencias tiene una pestaña por tema: **Sitio** (código MPC del observatorio, nombre, coordenadas), **Reporte**
(observadores, medidores, contacto, institución, correo, apertura, relación focal, tipo de telescopio, CCD o CMOS, y
opcionalmente la línea TEL, el ACK y un comentario: si TEL queda vacía se arma sola, p. ej. `0.35-m f/3.0 reflector + CCD`),
**Instrumento** (focal, píxel, saturación, tolerancias), **Catálogo**, **Detección** (umbral, píxeles mínimos, FWHM
mínima, apertura), **Reducción** (orden del ajuste, residuo máximo, radio de emparejado) y **Tiempo e informe**.
El botón **Importar de Astrometrica…** lee un archivo `.cfg` de Astrometrica (también `astrometria --import-cfg`).

### Lo básico (desde la 0.1)
Serie de imágenes FITS ordenada por hora, lector FITS propio y desconfiado, visor con niveles y blink, detección de
estrellas con filtro adaptado y centroide por ajuste gaussiano, cabecera, tres renglones de información, visión
nocturna, aspecto clásico Unix y una tecla para cada cosa (F1 las lista).

## Instalar

| Sistema | Cómo |
|---|---|
| **Windows** 7, 8, 8.1, 10 y 11 | [**Bajar el instalador**](https://github.com/sculptor-astro-soft/astrometria/releases/download/windows/astrometria-win7-setup.exe) y abrirlo ([más abajo](#windows-7-8-81-10-y-11-desde-la-010)) |
| **GNU/Linux**: Slackware, Debian, Ubuntu, Fedora… | [con la suite](#con-la-suite) (`./install.sh astrometria`) o [compilando](#gnulinux) |
| **BSD**: FreeBSD (y GhostBSD), NetBSD | [con la suite](#con-la-suite) o [compilando con `gmake`](#bsd) |

### Windows 7, 8, 8.1, 10 y 11 (desde la 0.10)

Para **Windows 7 en adelante** (7, 8, 8.1, 10 y 11) hay un instalador. Es de 32 bits y anda también en los de 64:

- **[Instalador](https://github.com/sculptor-astro-soft/astrometria/releases/download/windows/astrometria-win7-setup.exe)**:
  instala en «Archivos de programa\Sculptor Observatorium\Astrometria», con acceso en la carpeta «Sculptor
  Observatorium» del menú Inicio, y se desinstala desde «Agregar o quitar programas».
- **[Portable](https://github.com/sculptor-astro-soft/astrometria/releases/download/windows/astrometria-win7-i686.zip)**:
  se descomprime en cualquier lugar (también un pendrive) y se abre `bin\astrometria.exe`. No instala nada.

Los dos se arman solos con cada cambio y están en la release
[«windows»](https://github.com/sculptor-astro-soft/astrometria/releases/tag/windows), que siempre tiene la última
versión. Traen todo lo que hace falta: GTK, las fuentes y `curl` para las descargas. La configuración y las órbitas
quedan en `%LOCALAPPDATA%\astrometria`. Al desinstalar, Windows pregunta si también se borran; por omisión se
conservan.

Para compilar la versión de Windows desde Linux, ver `windows/README.md` en
[Sculptor Observatorium](https://github.com/sculptor-astro-soft/observatorium).

Para instalar varias apps de una vez, el instalador de toda la suite (se eligen cuáles):
[**SculptorObservatorium-win7-setup.exe**](https://github.com/sculptor-astro-soft/observatorium/releases/download/windows/SculptorObservatorium-win7-setup.exe).

### Con la suite

Astrometria se puede instalar sola o junto con las demás apps con el instalador de
[Sculptor Observatorium](https://github.com/sculptor-astro-soft/observatorium):

```sh
git clone https://github.com/sculptor-astro-soft/observatorium.git
cd observatorium
./install.sh astrometria          # solo Astrometria; sin nombres, todas las apps
```

### Compilar desde el código

```sh
make            # el programa
make test       # las pruebas del núcleo, los reportes y las órbitas, sin GTK
make install    # en /usr/local; PREFIX=/usr para /usr, DESTDIR para armar paquetes
```

Hace falta GTK 2.24 (con Cairo y Pango), gettext (`msgfmt`) y un compilador de C99.
`curl` (o `wget`) se usa para bajar Gaia DR3 de VizieR y la lista de observatorios del MPC.

`make demo` arma en `demo/` una serie sintética de prueba, con un asteroide y su catálogo:
`./astrometria demo/*.fits`.

**Si falta algo**, `make` lo avisa antes de compilar y dice qué paquete instalar. Para comprobarlo a mano:

```sh
pkg-config --modversion gtk+-2.0      # tiene que decir 2.24.x
msgfmt --version                      # viene con gettext
```

Las pruebas (`make test`) no necesitan GTK: alcanza con un compilador de C. `make check` sigue andando: es lo mismo que `make test`.

#### GNU/Linux

**Slackware 15.0** (también de 32 bits): en una instalación completa está todo.

**Debian y Ubuntu:** GTK 2 sigue en los repositorios (Debian 12 y 13, Ubuntu 22.04 y 24.04).

```sh
sudo apt install build-essential pkg-config libgtk2.0-dev gettext git curl
git clone https://github.com/sculptor-astro-soft/astrometria.git
cd astrometria
make
make test
sudo make install          # o ./astrometria sin instalar
```

**Fedora:** `sudo dnf install gcc make pkgconf-pkg-config gtk2-devel gettext git curl`

#### BSD

**FreeBSD** (y GhostBSD), con GNU make (desde la 0.10):

```sh
pkg install gtk2 pkgconf gettext-tools gmake git curl
git clone https://github.com/sculptor-astro-soft/astrometria.git
cd astrometria
gmake
gmake test
gmake install              # en /usr/local
```

FreeBSD no trae `curl` ni `wget`: hace falta uno de los dos para bajar los catálogos y las órbitas.

**NetBSD**, con los paquetes de pkgsrc (`pkgin`) y GNU make. GTK y gettext quedan en `/usr/pkg`, y el
Makefile los busca ahí solo:

```sh
pkgin install gtk2+ pkg-config gettext-tools gmake git curl
git clone https://github.com/sculptor-astro-soft/astrometria.git
cd astrometria
gmake
gmake test
gmake install              # en /usr/local, como root (su, sudo o doas)
```

**OpenBSD y DragonFly:** lo mismo, con GTK 2 de sus paquetes (en OpenBSD, `pkg_add gtk+2 gettext-tools gmake git`) y
`gmake`.

### Si tenías Astrographia (desde la 0.10)

Astrometria se llamaba **Astrographia** hasta la 0.10. El programa ahora es `astrometria`, y el repositorio es
`sculptor-astro-soft/astrometria`. Los enlaces viejos de GitHub siguen llevando al nuevo.

- **Tus archivos se mudan solos**. La primera vez que abrís Astrometria, la configuración, los datos y el caché pasan
  a las carpetas nuevas:
  - de `~/.config/astrographia` a `~/.config/astrometria`, y `astrographia.ini` pasa a llamarse `astrometria.ini`;
  - de `~/.local/share/astrographia` a `~/.local/share/astrometria`: las órbitas de los asteroides, tus órbitas
    propias y la lista de observatorios;
  - de `~/.cache/astrographia` a `~/.cache/astrometria`.

  En el lugar viejo queda un enlace a la carpeta nueva, así siguen valiendo las rutas guardadas.
- **El programa viejo hay que sacarlo a mano**. `make install` avisa si lo encuentra. Para sacarlo sin borrar tus
  archivos, que ya están en las carpetas nuevas:

  ```sh
  /usr/local/share/astrographia/uninstall.sh --keep-data
  ```
- **Las imágenes ya reducidas siguen valiendo**. Las palabras clave `ASTG…` de la cabecera (constantes de placa,
  punto cero) no cambian de nombre, y la placa se reconoce como de Astrometria. Tampoco cambian los formatos de las
  órbitas propias (`.agorb`) ni del catálogo de asteroides.

### Desinstalar

```sh
./uninstall.sh                                   # desde el código fuente
/usr/local/share/astrometria/uninstall.sh    # sin el código: make install deja una copia
```

Borra **solo Astrometria**: el programa, sus datos, las traducciones, la entrada del menú, el ícono y la documentación.
Después **pregunta si se borran también tus archivos de Astrometria** (`~/.local/share/astrometria`, `~/.config/astrometria`,
`~/.cache/astrometria`); por omisión se conservan. Si hace falta, pide `sudo` solo; los archivos que borra son los del
usuario que lo llamó.

**Nunca toca lo que comparten todas las apps** (`~/.config/sculptor-astro-soft`: el idioma y el perfil del
observador). Eso se ofrece borrar solo al desinstalar la suite entera, con `observatorium/uninstall.sh`.

Busca solo dónde está instalada (si no, en `/usr/local`); para otro lugar, `--prefix`. Sin preguntas: `--purge` borra
también tus archivos y `--keep-data` los conserva; `--dry-run` muestra lo que borraría. `make uninstall` borra solo
lo instalado.

## Uso

### Línea de comandos

```sh
astrometria imagen1.fits imagen2.fits ...      # abre la ventana con la serie
astrometria --info imagen.fits                  # tamaño, estadística, hora, filtro y WCS
astrometria --detect imagen.fits                # lista de estrellas en la terminal
astrometria --detect --csv estrellas.csv *.fits # tablas CSV (estrellas.csv.1, .2, … con varias imágenes)
astrometria --solve --refs imagen.fits          # reducción de placa y residuos de las estrellas de referencia
astrometria --import-cfg Astrometrica.cfg       # toma sitio, instrumento y parámetros de Astrometrica
astrometria --fix-header *.fits                 # lista lo que se puede completar o corregir en las cabeceras
astrometria --fix-header --apply --backup *.fits  # y lo escribe (solo la cabecera), con copia .bak
astrometria --solve --wcs --log red.log *.fits  # reduce, guarda el WCS en cada imagen y escribe el registro
astrometria --orbit noche1.txt noche2.psv       # órbita y efemérides a partir de reportes al MPC
astrometria --orbit reportes.txt --list         # los objetos que hay en los reportes
astrometria imagenes*.fits reporte.txt          # abre la serie y deja el reporte listo para la órbita
astrometria --update-asteroids                  # descarga y prepara las órbitas de los asteroides (MPCORB)
astrometria --update-asteroids --file MPCORB.DAT.gz  # prepara un archivo ya descargado
astrometria --asteroids --mag 18 imagen.fits    # los asteroides conocidos del campo (hace falta WCS)
astrometria --asteroids --orbit X0001.agorb imagen.fits  # y también una órbita propia
astrometria --asteroids --ellipses --jpl imagen.fits     # con las elipses de incertidumbre (U, CEU, JPL)
astrometria --solve --uncalibrated --wcs cruda.fits      # reducir una imagen sin calibrar, a sabiendas
astrometria --update-asteroids --uncertainties --file astorb.dat.gz  # las CEU del astorb, además del MPCORB
```

Opciones de `--orbit`: `--object D` (si no, el objeto con más posiciones), `--ephem "2026-12-02 03:00"` (comienzo de
las efemérides; si no, la noche siguiente a la última posición), `--step H` (horas, 24), `--n N` (renglones, 7),
`--code XXX` (lugar de las efemérides), `--obscodes` (volver a bajar la lista de observatorios) y `--out ARCHIVO`.

Para probar la serie de demostración con su propio catálogo:
`astrometria --solve demo/*.fits --catalog demo/catalogo.csv`, o en la ventana elegir «Tabla CSV propia» en
Preferencias → Catálogo.

Opciones de `--detect`: `--sigma K` (umbral, 5), `--minpix N` (5), `--moments` (centroide sin ajuste gaussiano),
`--gain G` (e⁻/ADU si la cabecera no trae EGAIN ni GAIN) y `--mid` (DATE-OBS marca la mitad de la exposición).

Opciones de `--fix-header`: `--apply` (escribe), `--backup` (copia `.bak` antes) y `--only AIRMASS,JD-HELIO` (solo
esas palabras). El sitio, el observador y el equipo salen de la configuración.

Opciones de `--update-asteroids`: `--source mpcorb|nea|astorb` (si no, la elegida en la ventana) y `--file F` (un
archivo ya descargado, también `.gz`). Usa `curl` o, si no está, `wget`. Opciones de `--asteroids`: `--mag M`
(magnitud límite V, 19), `--orbit F.agorb` (una órbita propia; se puede repetir), `--ellipses` (los ejes y el ángulo
de posición de las tres elipses), `--sigma 1|3` y `--jpl` (pide antes la covarianza a JPL de cada asteroide). Con
`--uncertainties`, `--update-asteroids` guarda de ese archivo solo las incertidumbres, para las elipses de la otra
fuente.

### Teclas

**K** muestra los asteroides del campo, **I** identifica los objetos medidos, **J** pide a JPL la covarianza del
asteroide elegido, **M** mide, **F** sigue el objeto en la
serie, **T** mide sobre la traza, **C** el catálogo. **X** e **Y** espejan la vista, **]** y **[** la giran 90° en
sentido horario y antihorario, **N** pone el norte arriba. **F1** las lista todas.

## Datos y archivos

- `~/.config/astrometria/astrometria.ini`: la configuración (sitio, reporte, instrumento, catálogo, la fuente de las
  órbitas de asteroides y la lista de órbitas propias que se muestran).
- `~/.cache/astrometria/`: las estrellas de Gaia DR3 bajadas de VizieR, por campo.
- `~/.local/share/astrometria/asteroids.bin`: las órbitas de los asteroides ya preparadas (unos 130 MB con el MPCORB
  completo). El archivo descargado se borra después de convertirlo.
- `~/.local/share/astrometria/asteroids-unc.bin`: las incertidumbres de la otra fuente (U del MPCORB o CEU del
  astorb), si se descargaron (unos 60 MB).
- `~/.cache/astrometria/jpl/`: las órbitas con covarianza pedidas a JPL, una por asteroide (`596.json`); se vuelven
  a pedir después de un mes.
- `~/.local/share/astrometria/orbitas/`: las órbitas propias (`.agorb`), guardadas desde la ventana Órbita.
- `~/.local/share/astrometria/ObsCodes.html`: la lista de observatorios del MPC, para las órbitas; se actualiza
  junto con las órbitas si tiene más de seis meses.
- `astrometria.log`, junto a las imágenes: el registro de las reducciones, como el de Astrometrica.

El idioma de la interfaz se comparte con las demás apps de la familia, en `~/.config/sculptor-astro-soft/`.

En **Windows**, `~/.config/astrometria` y `~/.local/share/astrometria` son la misma carpeta,
`%LOCALAPPDATA%\astrometria`, y el idioma queda en `%LOCALAPPDATA%\sculptor-astro-soft`. El caché (`~/.cache`) va a
la carpeta de archivos temporales de Internet de Windows.

## Convenciones

- Las coordenadas de píxel siguen la convención FITS: el centro del primer píxel es (1, 1), igual que en DS9, IRAF y
  MaxIm DL.
- La hora de cada imagen es la **mitad de la exposición** en UTC: DATE-AVG o MJD-AVG si están; si no, DATE-OBS
  (+ TIME-OBS en cabeceras viejas) más la mitad de EXPTIME. Si la cámara escribe DATE-OBS a mitad de la exposición,
  se indica en Preferencias.
- SNR (Merline y Howell 1995): σ² = g·N + n_ap·(1 + n_ap/n_cielo)·(g·σ_cielo)², SNR = g·N/σ, con σ_cielo medido en el
  anillo.

## Núcleo común

La carpeta `core/` es [**Sculptor Astro Core**](https://github.com/sculptor-astro-soft/sculptor-astro-core), el núcleo
que Astrometria comparte con Photometria. Incluye FITS, estadística, fondo, detección, medición de estrellas, WCS,
tiempos, catálogos, emparejado por triángulos y alineado, reducción de placa, órbitas, el catálogo de asteroides
con sus incertidumbres, las covarianzas de JPL y el saneamiento de cabeceras. Es C99 con libm, sin GTK, y tiene
sus propias pruebas en `core/tests`, que `make check` corre junto con las de la aplicación.

Está como subárbol de git: viene con el código de Astrometria y no hace falta bajarlo aparte. Los arreglos se hacen
en el repositorio del núcleo, y se traen con:

```
git subtree pull --prefix=core https://github.com/sculptor-astro-soft/sculptor-astro-core main
```

## Hoja de ruta

| Versión | Contenido |
|---|---|
| 0.1 | Serie FITS, visor, niveles, blink, detección y medición de estrellas, cabecera, visión nocturna |
| 0.2 | Gaia DR3 (VizieR, paquetes de Uranographia o CSV), reducción de placa de orden 1–3, alineado y animación, medición cuadro por cuadro, reporte MPC (80 columnas y ADES), configuración e importación de Astrometrica |
| 0.3 | Histograma de Photometria, panel de serie angosto, alineado en la imagen del medio, botón de círculos, ventana de confirmación de cada marca con perfil radial y avisos |
| 0.4 | Registro de la reducción (astrometria.log), WCS TAN-SIP en la cabecera y alineado por WCS; órbitas: Väisälä para una noche, Gauss y mínimos cuadrados con perturbaciones planetarias para varias, desde mediciones o reportes MPC/ADES; efemérides y posición prevista en la imagen |
| 0.5 | Fotometría en la banda del filtro (G, V, R, I, g, r, i desde Gaia G y BP−RP), estrellas de color solar para el punto cero, aviso de filtros mezclados |
| 0.6 | Velocidad del blink, aviso de imágenes sin calibrar, panel derecho más angosto |
| 0.7 | Seguir el objeto en la serie desde una o dos marcas (F); astrometría sobre la traza para objetos rápidos (T) |
| 0.8 | Reporte al MPC con controles de calidad (movimiento uniforme, saltos, velocidad, horas repetidas, magnitudes, cabecera), selección de posiciones; datos del observatorio, telescopio y detector en Preferencias → Reporte |
| 0.9 | Saneamiento de las cabeceras FITS (fecha y hora, sitio, coordenadas, masa de aire, tiempo sidéreo, JD heliocéntrico, cámara), común con Photometria |
| **0.10** | Asteroides conocidos en el campo (MPCORB, NEA.txt o astorb) con la dirección del movimiento y magnitud límite; descarga en segundo plano; identificación de lo medido; órbitas propias guardadas y mostradas sobre la imagen; elipses de incertidumbre (U del MPCORB, CEU del astorb, covarianza de JPL, ajuste propio y familia de Väisälä); vista girada 90° y norte arriba; toda comparación sobre imágenes con solución de placa (de Astrometria o de otro programa; un WCS solo se reemplaza al reducir), aviso y Photometria para las sin calibrar |
| 0.11 | Cometas conocidos en el campo (CometEls); objetos móviles: *track & stack* |
| 0.12 | Búsqueda automática de objetos nuevos |
| 1.0 | Órbitas de cometas con parámetros no gravitacionales, ADES XML, efemérides en Uranographia |

## Créditos

- Fuentes de la presentación: Marcellus SC y EB Garamond (SIL Open Font License, en `data/fonts`).
- Módulos comunes de la familia (iguales en todas las apps): `splash` (la presentación), `i18n` (los idiomas),
  `app_icon` (el ícono) y `sculptor_icons` (la barra de herramientas).
- Dos rutinas de [ERFA](https://github.com/liberfa/erfa) (la Tierra y los planetas), en `core/erfa/`, con su licencia BSD.
- El núcleo (`core/`) es [Sculptor Astro Core](https://github.com/sculptor-astro-soft/sculptor-astro-core), compartido con Photometria.
- Órbitas de los asteroides: el **MPCORB** y el **NEA.txt** del [Minor Planet Center](https://minorplanetcenter.net/iau/MPCORB.html)
  (IAU), y el **astorb** del [Observatorio Lowell](https://asteroid.lowell.edu/astorb/) (E. Bowell y colaboradores),
  cuya preparación se financió con fondos de la NASA y del Observatorio Lowell. La lista de observatorios es la del MPC.
- Las posiciones, magnitudes y movimientos de los asteroides se compararon con [JPL Horizons](https://ssd.jpl.nasa.gov/horizons/).
- Las covarianzas de las órbitas vienen de la [API del Small-Body Database](https://ssd-api.jpl.nasa.gov/doc/sbdb.html)
  de JPL (NASA). El parámetro U, de la [definición del MPC](https://docs.minorplanetcenter.net/mpc-ops-docs/orbits/uncertainty-parameter/);
  la CEU, de Muinonen y Bowell (1993), como la calcula el astorb.
- El saneamiento de cabeceras (`core/hdrfix` y la ventana `src/hdrfixui`) es el mismo archivo en Photometria. Usa la
  precesión y el Sol de Meeus (*Astronomical Algorithms*), la masa de aire de Hardie (1962) y de Kasten y Young
  (1989), y las palabras clave de la norma FITS 4.0, de la convención SBFITSEXT (SBIG, MaxIm DL) y de NOAO/IRAF.

## Autor

**MSc. Santiago Roland**, astrónomo, [Sculptor Astro Soft](https://sculptor-astro.net).

Para el desarrollo de esta aplicación se utilizó la asistencia de herramientas de inteligencia artificial.

## Licencia

GNU General Public License, versión 3 o posterior (ver [`LICENSE`](LICENSE)). © 2026 Santiago Roland, Sculptor Astro Soft.
