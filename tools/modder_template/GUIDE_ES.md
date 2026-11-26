# Accesorios para BT3 Tag Team: guía para modders

> Para hacer una pieza alcanza con el LEEME.txt del paquete "Accesorios BT3" y su COMPROBAR.bat (parte 296: el
> .json se arma solo y no hace falta instalar Python). Esta guía es el detalle técnico. En el paquete,
> `template_<parte>.glb` se llama `PLANTILLA_<carpeta>_EN.glb`, y `PLANTILLA_<carpeta>_ES.glb` es la misma con todos
> sus textos en español (`template_<parte>_es.glb`, parte 296b).

Un accesorio es un objeto chico y rígido (un gorro, anteojos, un collar, una placa en la espalda, una pulsera, un
cinturón...) que el juego dibuja en una parte de CUALQUIER personaje y que sigue a esa parte cuando el personaje se
mueve. Lo hacés en Blender (o en cualquier programa que exporte glTF 2.0) y nosotros lo convertimos al formato del juego
con `acc_convert.py`.

## 1. Qué se entrega: tres archivos

| Archivo | Qué es |
|---|---|
| `mi_pieza.glb` | la pieza 3D, glTF 2.0 binario (Blender: Archivo > Exportar > glTF 2.0) |
| `mi_pieza.png` | su textura (una sola imagen) |
| `mi_pieza.json` | un texto corto: en qué parte del cuerpo va |

`mi_pieza.json` (copiá el `sample_<parte>.json` de la parte elegida y cambialo):

```json
{
  "version": 1,
  "name": "Sombrero de paja",
  "author": "tu nombre",
  "part": "head",
  "model": "mi_pieza.glb",
  "texture": "mi_pieza.png"
}
```

`part` es una de: `head` (cabeza), `face` (cara: anteojos, máscaras), `neck` (cuello), `back` (espalda), `wrist_left`
(muñeca izquierda), `wrist_right` (muñeca derecha), `waist` (cintura). `wrist_left` es la muñeca izquierda DEL PERSONAJE
(a tu derecha cuando el personaje te mira).

## 2. La plantilla

| Archivo | Para qué |
|---|---|
| `template_<parte>.glb` (7 archivos) | **empezá acá.** Un maniquí genérico ubicado de modo que el PUNTO ANCLA de la parte quede en el origen, la ZONA de la parte dibujada como una caja de color semitransparente, el ancla (bola amarilla) y sus ejes (rojo +X, verde +Y, azul +Z), una regla en centímetros y los límites escritos en la escena |
| `mannequin_reference.glb` | el maniquí entero parado en el piso con las 7 zonas y anclas y una regla en metros: para ver dónde está cada parte |
| `sample_<parte>.json` | el JSON de la sección 1 para cada parte |

Abrí una plantilla en Blender: **Archivo > Importar > glTF 2.0 (.glb/.gltf)**. Cada objeto tiene un nombre que dice qué
es (`ZONE head - max 0.50 x 0.60 x 0.50 m`, `ANCHOR head (node 0x2F) = origin of a head piece`, `AXIS +Z = FRONT ...`,
`RULER ...`, `LIMITS ...`). Las zonas son semitransparentes: usá el sombreado de la vista **Material Preview** para ver a
través. Los números de cada zona también están en las Propiedades Personalizadas del objeto (Propiedades de objeto >
Propiedades personalizadas).

El maniquí es un cuerpo genérico hecho con formas simples sobre las posiciones de las articulaciones del esqueleto de
referencia. NO es un modelo del juego. Tiene las proporciones del cuerpo de referencia del juego (Goku (Early): 1,93 m
hasta el techo del pelo).

## 3. Las reglas

- **Origen = punto ancla.** El punto (0, 0, 0) de tu archivo es el punto ancla de la parte (la articulación del hueso del
  que cuelga la pieza). En `template_<parte>.glb` el ancla ya está en el origen: modelá la pieza donde tiene que ir sobre
  el maniquí y NO la muevas después.
- **Ejes** (la exportación glTF de Blender con "+Y Up", la opción por defecto): en el archivo exportado +Y es arriba, +Z
  es el frente (hacia donde mira el personaje), +X es la izquierda del personaje. En el propio Blender eso es: Z arriba,
  el personaje mira hacia −Y de Blender (la vista Frontal, numpad 1, le ve la cara), +X su izquierda. No hay que cambiar
  nada: solo dejar marcado "+Y Up".
- **Unidades**: metros (la escala de unidades por defecto de Blender, 1,0). 1 m = 10 unidades del juego.
- **Pose**: el maniquí está en pose T: brazos a lo largo de X, palmas hacia abajo, pulgares hacia adelante. Una pulsera
  rodea el antebrazo a lo largo de X. Después la pieza sigue al hueso en todas las animaciones.
- **Tamaño**: quedate ADENTRO de la zona de color de tu parte. La zona es el lugar máximo que tiene una pieza de esa parte:

| Parte | Ancla (hueso) | Ancla en el maniquí (X, Y, Z) m | Zona alrededor del ancla: X / Y / Z (m) | Tamaño máx. (m) | Para |
|---|---|---|---|---|---|
| head | cabeza 0x2F | 0; 1,625; 0,014 | −0,25..0,25 / −0,05..0,55 / −0,25..0,25 | 0,50 x 0,60 x 0,50 | gorros, cascos, cuernos, aureolas |
| face | cabeza 0x2F | 0; 1,625; 0,014 | −0,20..0,20 / −0,12..0,20 / 0,00..0,30 | 0,40 x 0,32 x 0,30 | anteojos, máscaras, visores |
| neck | cuello 0x2E | 0; 1,528; −0,013 | −0,16..0,16 / −0,12..0,10 / −0,16..0,20 | 0,32 x 0,22 x 0,36 | collares, bufandas |
| back | pecho 0x11 | 0; 1,314; 0,044 | −0,30..0,30 / −0,45..0,40 / −0,60..−0,10 | 0,60 x 0,85 x 0,50 | espadas, báculos, mochilas, alas |
| wrist_left | muñeca izq. 0x23 | 0,737; 1,454; −0,026 | −0,15..0,05 / −0,10..0,10 / −0,10..0,10 | 0,20 x 0,20 x 0,20 | pulseras, relojes |
| wrist_right | muñeca der. 0x15 | −0,737; 1,454; −0,026 | −0,05..0,15 / −0,10..0,10 / −0,10..0,10 | 0,20 x 0,20 x 0,20 | pulseras, relojes |
| waist | cintura 0x03 | 0; 1,009; 0,061 | −0,30..0,30 / −0,20..0,30 / −0,25..0,25 | 0,60 x 0,50 x 0,50 | cinturones, fajas, bolsitos |

  Números útiles (alrededor del ancla de la cabeza): techo de la cabeza +0,198 m, techo del pelo +0,309 m, media anchura
  de la cabeza 0,166 m, la cara (medida sobre la propia malla del cuerpo de referencia): los OJOS a la altura del ancla (0,00 a +0,01 m;
  la línea negra EYES de la plantilla), la boca a unos −0,065 m, el mentón −0,115 m, el nacimiento del pelo
  +0,085 m, la superficie de la cara hasta unos +0,13 m hacia adelante. Los anteojos van a la altura de los ojos, ~1,5 cm
  delante de la cara. La espalda del pecho está unos 0,21 m detrás del ancla de la
  espalda. El antebrazo va del codo (0,237 m hacia el cuerpo) al ancla de la muñeca; la mano sigue unos 0,17 m más.
  El ancla de la cintura es la articulación de la cadera, MÁS ABAJO que la línea del cinturón: la faja del cuerpo de
  referencia está de +0,12 a +0,19 m POR ENCIMA del ancla de la cintura (la línea negra BELT de la plantilla, a
  +0,154 m), media anchura 0,17 m, adelante +0,13 m, atrás −0,13 m; el pantalón termina a +0,116 m. Un cinturón rodea
  esa franja, un poco por fuera.
- **Todos los personajes**: el juego usa la misma pieza en todos. El juego la ajusta solo a cada personaje (y a cada
  forma): la agranda / achica y la mueve de los números del maniquí a la cabeza, la cara, el cuello, la espalda, las muñecas
  o la cintura de ese personaje (una tabla hecha a partir de los propios modelos del juego, chicos, grandes y gigantes
  incluidos). Modelás UNA pieza, sobre el maniquí; no hacen falta versiones por personaje. Los pelos grandes atraviesan
  los gorros.

## 4. Límites (el conversor rechaza una pieza que los pase)

- **600 vértices de tira** después de convertir (unos 300 a 500 triángulos: cada vértice partido por una costura de UV o
  un borde duro cuenta otra vez; menos costuras = más triángulos) y una cadena de dibujo de **32 KB**.
- **Una textura**, PNG con lados potencia de dos de **8 a 256** píxeles; **128 x 128 recomendado** (más grande da un
  aviso). Cualquier cantidad de colores: se reduce a **256 colores**. Sin transparencia: la pieza es opaca.
- **Un material** (si la pieza tiene varios, todos usan la única PNG del JSON: usá una textura atlas).
- Hace falta un **mapa UV**. Las normales se toman del archivo (suaves o duras como las dejes en Blender).
- Sin armadura / huesos, sin animación, sin shape keys (se ignoran). Sin compresión Draco.

## 5. Cómo modelar, paso a paso

1. Importá `template_<parte>.glb` de tu parte (Archivo > Importar > glTF 2.0).
2. Agregá tu malla y modelala alrededor del origen, adentro de la zona de color. Que sea liviana (ver los límites).
3. Desplegá las UV y pintá / asigná UNA textura de imagen (la PNG que vas a entregar).
4. Aplicá escala y rotación del objeto (Objeto > Aplicar > Todas las transformaciones) para que se exporte lo que ves; NO
   muevas el origen de la escena.
5. Poné al objeto el nombre que quieras (por ejemplo `mi_pieza`); el nombre de la pieza en el juego es el `name` del JSON.
6. Seleccioná SOLO tu pieza (no el maniquí, las zonas, las etiquetas...) y exportá (sección 6).

## 6. Exportar desde Blender (Archivo > Exportar > glTF 2.0)

- Formato: **glTF Binary (.glb)**.
- Incluir: **Limitar a > Objetos seleccionados** marcado (así no se exportan los objetos de la plantilla).
- Transformar: **+Y Up** marcado (por defecto).
- Datos > Malla: **Aplicar modificadores**, **UVs** y **Normales** marcados; Tangentes y Colores de vértice desmarcados.
- Datos > Material: Exportar (o Marcador de posición; la textura sale de tu PNG igual).
- Datos > Compresión: **desmarcada**.
- Animación: **desmarcada** (Animación, Shape Keys, Skinning).
- Guardalo como `mi_pieza.glb` al lado de `mi_pieza.png` y `mi_pieza.json`.

(En Blender en inglés: Include > Limit to > Selected Objects; Transform > +Y Up; Data > Mesh > Apply Modifiers / UVs /
Normals; Data > Compression; Animation.)

## 7. Comprobalo vos mismo

Hace falta Python 3 (sin paquetes extra). `acc_convert.py` viene con esta plantilla (una carpeta arriba: `tools/acc_convert.py`; copialo al lado de tus archivos o pasá su ruta). Desde la carpeta con tus tres archivos:

```
python acc_convert.py --check mi_pieza.json
```

Muestra los límites con tus números (OK / OVER THE LIMIT), el tamaño de la pieza, la caja de su zona, si está adentro de
la zona (y si no, cuánto sobresale y por dónde) y en qué zonas cae. La última línea dice `RESULT: ACCEPTED` (aceptada),
`ACCEPTED, with warnings` (aceptada con avisos) o `NOT ACCEPTED` (no aceptada). Salida real del ejemplo `example/glasses.json` (anteojos redondos para la cara, hechos sobre `template_face.glb`):

```
CHECK glasses.json
  part: face (anchor node 0x2F; origin of the glTF = that anchor point)
  limits:
    strip vertices   484 / 600   OK   (344 triangles in 18 batches)
    drawing chain  24912 / 32768 bytes   OK
    texture        32 x 32 (each side a power of two, 8..256; 128 x 128 recommended)   OK   3 colours (-> 256)
  size: 0.257 x 0.080 x 0.142 m (X x Y x Z); the face zone allows 0.40 x 0.32 x 0.30 m
  box around the anchor (m): X -0.128..0.128  Y -0.035..0.045  Z 0.009..0.151
  face zone (m):              X -0.200..0.200  Y -0.120..0.200  Z 0.000..0.300
  zone: inside the face zone
  falls in: face 100 %, head 100 %, neck 47 %
RESULT: ACCEPTED
```

Si aparece "falls in: no zone at all", lo más probable es que el origen no esté en el punto ancla o que los ejes estén mal
(exportá con +Y Up). Sin `--check` el mismo comando escribe `mi_pieza.bt3acc` (lo que carga el juego); no hace falta
mandarlo.

## 8. Cómo se ve la pieza en el juego

El juego la dibuja con la luz y el sombreado tipo dibujo animado del propio personaje y con el contorno negro. No destella
en rojo con el personaje cuando recibe un golpe. No se dibuja en un personaje fusionado (vuelve al terminar la fusión). Es
igual para todos los jugadores online (sin ajuste por jugador).
