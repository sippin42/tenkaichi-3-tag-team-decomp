# Cómo agregar un idioma (guía para traductores)

Esta guía es para quien traduce, no hace falta saber programar. Para los detalles técnicos ver
[Translations](translations.md).

## 1. Qué se traduce y qué no

Se traduce **texto**: el que el juego escribe con letras, no el que viene dibujado en una imagen.

| Se traduce | Archivo |
|---|---|
| Texto del juego original: menús, descripciones de los modos, historia y subtítulos, tutoriales, menú de pausa, nombres de personajes | `ui/<código>.json` (se arma desde una planilla, ver 4) |
| Menús del port: menús online (Tenkaichi Budokai Online), menú Tag Team, menú de entrenamiento, mensajes del port (salir del juego, conexión, actualizaciones) y el panel de ajustes F1 (líneas `f1/...`) | `port/<código>.json` |
| Rótulos de los menús principales y de la pelea que el port redibuja con una fuente (Menú principal, Opciones, nombres de escenarios, "¡Listos!") | `labels/<código>.json` (copia de `labels/en.json`: cambiar solo `text`; los números y marcas quedan igual; el espacio es fijo: un texto largo se achica) |
| Lector de pantalla (accesibilidad) | `a11y_<código>.txt` (ver 8) |

**No se traduce** (no hay nada que hacer con esta guía):
- **Letras pintadas dentro de imágenes** (títulos dibujados, carteles de los menús, "Ready!", "K.O.!"...): dependen de los
  archivos gráficos del juego. Quedan como están.
- **Voces y locutor**: son grabaciones del disco (inglés o japonés).
- El panel Lab (Ctrl+Shift+F1, herramienta de TAS), las listas de movimientos de cada personaje (más adelante) y el
  menú del final de una pelea online de 4 (todavía no pasa por el diccionario). El panel F1 sí se traduce desde la
  1.0.2 (líneas `f1/...` de `port/<código>.json`).
- Algunas líneas del menú Tag Team y de la página de técnicas del entrenamiento ya están en el archivo pero marcadas
  `"pending"`: el juego todavía no las busca (se ven en inglés). Se pueden traducir igual; van a aparecer cuando el
  juego las busque.

## 2. Códigos de idioma

| Idioma | Código (= nombre del archivo) | `name` (como se ve en la lista) |
|---|---|---|
| Español | `es` | `Español` |
| Portugués de Brasil | `pt-BR` | `Português (Brasil)` |
| Francés | `fr` | `Français` |
| Alemán | `de` | `Deutsch` |
| Italiano | `it` | `Italiano` |

El código va en minúsculas (la región después de un guion: `pt-BR`). El archivo se llama igual que el código
(`es.json`, `pt-BR.json`) y su campo `"locale"` tiene que ser ese mismo código. El inglés es la base: lo que no se
traduce se ve en inglés.

## 3. Qué necesitás

- **Python 3** (gratis, python.org). En Windows se usa con `py`; en Linux / Mac con `python3`. Abajo dice `py`: en
  Linux / Mac cambialo por `python3`.
- **Las herramientas**: la carpeta `port/tools` del código del port (`ui_lines.py`, `tbo_strings.py`,
  `translation_check.py`). Lo más simple es una copia entera del repositorio (el dueño te la puede pasar en un .zip):
  los comandos de esta guía se escriben en una consola abierta en esa carpeta.
- **Los dos archivos que te pasa el dueño del juego** (paso 4). **No hace falta el disco del juego ni el juego** para
  traducir, solo para probar al final.
- Un editor de texto que guarde en UTF-8 (Notepad++, VS Code) y una planilla (LibreOffice Calc o Google Sheets; Excel
  puede cambiar números y fechas solo, mejor evitarlo).

## 4. Lo que hace el dueño del juego (una sola vez)

En la carpeta del repositorio, con su juego instalado (el juego escribe el catálogo inglés al arrancar):

    py port\tools\ui_lines.py exportar <juego>\gamedata\game-text\translations\ui\en.json texto_disco.csv
    py port\tools\tbo_strings.py es --name "Español" --out port_es.json

- `texto_disco.csv`: las **6.758 líneas distintas** del texto del disco (el disco tiene 47.533 renglones, pero muchas
  tablas repiten las mismas líneas: cada una aparece una sola vez). Lleva texto del disco: **es privado**, se le pasa al
  traductor, no se publica ni se sube al repositorio.
- `port_es.json`: los menús del port (unas 660 líneas), con la traducción en inglés como marca de "sin traducir".

Cuando el juego cambie, el dueño vuelve a correr los dos comandos: `tbo_strings.py` con `--out` sobre el archivo ya
traducido conserva lo traducido, agrega las líneas nuevas (en inglés) y saca las que ya no están; `ui_lines.py exportar`
con `--previo texto_disco_viejo.csv` copia las traducciones ya hechas.

## 5. Traducir los menús del port (`port_es.json`)

Abrilo con el editor de texto. Cada línea es así:

    "tbo/1440feee": {
      "original": "Players vs Players",
      "text": "Players vs Players",
      "note": "a mode of the Tag Team menu (a row)",
      "draw": "menu"
    },

Cambiá **solo lo que está entre comillas después de `"text":`**. Lo demás no se toca (`original`, la clave, `note`,
`draw`, `keep`, `pending`). Si `text` queda igual al inglés, el juego lo muestra en inglés. Arriba del todo, `"name"` es
el nombre del idioma en la lista y `"locale"` el código.

## 6. Traducir el texto del disco (`texto_disco.csv`)

Abrilo con LibreOffice Calc (juego de caracteres **Unicode (UTF-8)**, separado por **coma**, todas las columnas como
**texto**) o con Google Sheets (Archivo > Importar). Columnas:

| Columna | Qué es |
|---|---|
| `clave` | número de la línea. **No se toca.** |
| `usos` | cuántas veces aparece la línea en el juego (la traducción va a todas). |
| `ingles` | la línea en inglés. **No se toca.** |
| `traduccion` | **lo único que se llena.** Vacía = queda en inglés. |
| `nota` | ayuda automática ("tiene marcas del juego", "3 renglones"...). |
| `ids` | dónde está la línea en el disco. **No se toca.** |

La primera fila de datos, `#total`, es de control: no la borres. No borres, ordenes de otra forma ni agregues filas
de más: el importador se da cuenta y avisa. Un salto de línea dentro de una línea del juego se escribe `\n` (todo en la
misma celda); una barra invertida, `\\`. La fila de inglés vacío se deja vacía.

Al terminar: Guardar como > CSV (UTF-8, separado por coma; en LibreOffice, "Mantener el formato actual"). Después:

    py port\tools\ui_lines.py importar texto_disco.csv es --nombre "Español"

Eso escribe `translations\ui\es.json` (con todos los renglones del juego) y lo revisa (paso 7). Si la planilla se
rompió (se tocó el inglés o las claves, faltan filas), no escribe nada y dice qué fila mirar.

## 7. Verificar

    py port\tools\translation_check.py port_es.json translations\ui\es.json

(también sirve sobre el `.csv` antes de importarlo). Cada problema sale en una línea: archivo, clave (o fila), y el
motivo, con el comienzo del inglés para encontrarlo. Al final: `Resultado: N errores graves, M avisos`.

- **ERROR** (hay que corregirlo): el juego no usaría la línea o el archivo, o se vería mal.
- **AVISO** (mirarlo): puede que no entre o no se vea con alguna letra opcional.

Lo que hay que **mantener igual que en el inglés**:

| Qué | Ejemplo | Por qué |
|---|---|---|
| `%d`, `%02d`, `%s` (en el mismo orden) y `%%` | `Round %d` → `Ronda %d` | el juego pone ahí un número o un nombre; sin ellos la línea no se usa |
| `{nombre}` (en cualquier lugar) | `Your rival "{name}"...` → `Tu rival "{name}"...` | el juego pone ahí un nombre |
| marcas `<PAD=...>`, `<PADS=...>`, `<COL=...>`, `<UB0>` | `press <PAD=×>` → `apretá <PAD=×>` | son los dibujos de los botones y los colores |
| símbolos especiales del disco, como `㌧` | `Goten ㌧` → `Goten ㌧` | el juego los usa para dibujar algo |
| la cantidad de renglones: `\n` y `\|` | `Story\nMode` → `Modo\nHistoria` | las ventanas tienen un tamaño fijo |
| lo que pide `"keep"` (el `0` de `Player 0 joined!`) | `¡Se unió el jugador 0!` | el juego cambia ese 0 por el número del jugador |

Largos: un aviso sale si un renglón queda más de 1,4 veces más largo que el inglés (`--factor 1.6` cambia ese número).
Las ventanas del juego no se agrandan: un texto muy largo puede salirse o achicarse. Si hace falta otra cantidad de
renglones, `--lineas-libres` lo baja a aviso, pero hay que mirarlo en el juego.

Letras: las fuentes del port (DejaVu, Fira, Anton) tienen todas las de español, portugués, francés, alemán e
italiano (también `€`, `«»`, `œ`). Avisos que pueden salir: con la letra **Original** del juego (la del disco) no se
ven `€`, las comillas alemanas `„` ni `‘`; con la letra **Tag Team** (opcional, para los menús) faltan las
mayúsculas À Â Ã È Ê Ë Î Ï Ô Õ Ù Û Ì Ò Ä Ö, las letras ë ï ÿ ß œ Œ, `€`, `º ª`, `« »`, las comillas tipográficas
y `…` (sí tiene las de español y la mayoría de las minúsculas acentuadas). La ventana del menú principal del Tag Team (`"draw": "window_latin"`) solo
muestra letras hasta U+07FF (todas las de estos idiomas lo están) y 157 como mucho.

## 8. Probar en el juego

1. En la carpeta del juego, copiá los archivos a:
   - `gamedata\game-text\translations\port\es.json` (el `port_es.json` traducido, **renombrado** a `es.json`);
   - `gamedata\game-text\translations\ui\es.json`.
2. Arrancá el juego en ese idioma. Una forma: un archivo `probar_es.cmd` en la carpeta del juego con

       set BT3_MENU_LANG=es
       start "" Tenkaichi3Decomp.exe

   (vale solo para esa vez). Si no, el juego muestra el **selector de idioma** al arrancar cuando hay **2 o más idiomas
   instalados** (inglés + el nuevo) y todavía no se eligió uno; después se cambia en F1 > UI > Language (o con "Show
   language selector at startup").
3. Después de cambiar un archivo, **cerrá y volvé a abrir el juego** (el idioma se lee una vez al arrancar). Al
   cambiar el idioma en F1 aparece el botón **Reiniciar ahora**, que cierra el juego y lo vuelve a abrir en ese idioma.
   Una instalación nueva (sin `menu_lang` guardado) no pregunta: arranca en español si Windows está en español y si
   no en inglés.
4. Si una línea de un menú online no se ve traducida, la consola del juego (si está abierta) dice por qué
   (`translation of "..." not used`).

El idioma es de cada PC: en una partida online cada jugador ve el suyo (el juego quedó probado con un idioma de prueba
en línea, parte 230 de TRANSLATION_RECON.md; un idioma real todavía no se probó en línea).

Lector de pantalla (aparte): copiá `port/lang/a11y_es.txt` a `a11y_<código>.txt` y cambiá lo que está después de cada
tabulación (arriba de cada línea está su inglés). Se elige con el ajuste del lector (`a11y_lang`), no con el de los menús.

## 9. El disco europeo

**No hace falta para nada de esto.** El disco europeo (SLES-54945) trae los menús y la historia en inglés, español,
alemán, francés e italiano; un jugador que tenga ese disco puede importarlo (en la instalación, "Add languages...") y el
juego arma solo sus `ui/es.json`, `fr.json`, `de.json`, `it.json`. Esos archivos son del disco de cada jugador: no se
reparten. Un `ui/<código>.json` hecho con esta guía no se pisa con esa importación.

## 10. Repartir una traducción

`port/<código>.json` se puede compartir. `ui/<código>.json` y la planilla llevan el texto inglés del disco
(`original`): hablalo con el dueño del proyecto antes de publicarlos.
