# Sonda de relay (R0): ¿cuánto agrega el TURN de Cloudflare entre dos jugadores?

Parte 263 del Tag Team. Esta carpeta **no es parte del juego**: es una herramienta chica para MEDIR, con números reales,
lo que todavía no sabemos del relay del online:

1. a qué punto de Cloudflare (PoP) entra cada PC y con qué latencia;
2. si el servicio TURN de Cloudflare funciona en una cuenta gratis, y por qué puertos (UDP 3478, UDP 443, TCP, TLS);
3. **lo más importante:** si un paquete puede ir de una dirección de relay de Cloudflare a OTRA dirección de relay de
   Cloudflare ("hairpin", TURN -> TURN) y cuánto tarda ida y vuelta, con el tamaño y el ritmo de paquetes del juego
   (324 bytes; 68 por segundo y después 205 por segundo, como manda hoy cada copia a las otras tres);
4. opcional: lo mismo por conexión DIRECTA entre las dos PCs (como el juego original), para ver cuánto agrega el relay.

Hay dos piezas:
- `worker.js` + `wrangler.toml`: un Worker mínimo que se sube a TU cuenta de Cloudflare (la gratis). Responde dónde
  entraste (PoP y país), un eco para medir latencia, entrega credenciales TURN **de vida corta** (15 minutos como
  máximo) y tiene una "sala" para que dos PCs se encuentren con un código de 5 caracteres.
- `probe.mjs` + `turn.mjs`: el programa que corre en cada PC (Node.js, sin instalar nada más). Imprime un resumen y
  guarda un archivo `probe_report_....json`, que es **lo único que hay que mandar de vuelta**.

> Ningún agente ve tus claves. Las claves las creás vos en el panel de Cloudflare y las escribís vos en tu terminal.
> No hace falta tarjeta: si Cloudflare te pide una, **no la cargues**; anotá qué pantalla apareció y avisá (eso
> también es un resultado de la prueba).

---

## 0. Lo que necesitás

- **Node.js 18 o más nuevo.** Vos ya tenés Node 22. Tu amigo, si no lo tiene: https://nodejs.org -> botón "LTS" ->
  instalar con todo por defecto. Para comprobar, en una terminal: `node --version` (tiene que decir v18 o más).
- **Una** cuenta gratis de Cloudflare (la que decidiste usar; la otra no se toca).
- Esta carpeta (`tools\relay_probe`) en tu PC.

Abrí una terminal en la carpeta: en el Explorador de Windows entrá a `tools\relay_probe`, hacé clic en la barra de
direcciones, escribí `cmd` y Enter. Todos los comandos de abajo se escriben ahí.

---

## 1. Crear la clave TURN (en el navegador, lo hacés vos)

La documentación oficial dice que primero hay que crear una "TURN key" desde el panel (Dashboard) o la API, y que esa
clave es un secreto de largo plazo que se queda del lado del servidor:
https://developers.cloudflare.com/realtime/turn/generate-credentials/ (sección "Create a TURN key"; el enlace al panel
que da esa página es https://dash.cloudflare.com/?to=/:account/calls ).

1. Entrá a https://dash.cloudflare.com con tu cuenta.
2. En el menú de la izquierda buscá **Realtime** (o abrí directamente el enlace de arriba).
3. Entrá a **TURN Server** y apretá **Create** (o "Create TURN key"). Ponele un nombre cualquiera, por ejemplo
   `prueba-r0`.
4. Cloudflare te muestra dos datos: el **Turn Token ID** (el ID de la clave) y el **API Token**. El API Token se
   muestra **una sola vez**: copialo a un lugar privado tuyo (un bloc de notas que no compartas). No se lo pases a
   nadie, tampoco a Claude.

(Los nombres exactos de los botones salen de las instrucciones del Worker de emparejamiento del port,
`port/matchmaking/README.md`: "Realtime -> TURN Server -> Create. Note the Turn Token ID and the API token (shown
once)". La documentación de Cloudflare no describe los clics; si el panel cambió, buscá "TURN" dentro de Realtime.)

**Si en este paso Cloudflare pide una tarjeta, un plan pago o dice que Realtime/TURN no está disponible:** no cargues
nada. Sacá una captura de pantalla (o anotá el texto) y mandá eso: es exactamente lo que queremos saber.

---

## 2. Subir el Worker a tu cuenta (en la terminal, lo hacés vos)

```
npm install
```
Instala `wrangler` (la herramienta de Cloudflare) **solo dentro de esta carpeta** (subcarpeta `node_modules`), no en
todo Windows. Tarda uno o dos minutos.

```
npx wrangler login
```
Se abre el navegador: iniciá sesión en Cloudflare y aceptá. Volvé a la terminal cuando diga que el login funcionó.

```
npx wrangler deploy
```
Sube el Worker. Si es la primera vez que usás Workers en esa cuenta, puede preguntarte por un subdominio
`workers.dev`: elegí uno cualquiera. Al final imprime una dirección como
`https://relay-probe.TU-SUBDOMINIO.workers.dev`. **Esa es la dirección del Worker** (la vas a usar abajo como
`<URL>`).

Ahora las tres claves (cada comando te pide que pegues el valor; lo que pegás no se ve en pantalla, es normal):

```
npx wrangler secret put TURN_KEY_ID
```
pegá el **Turn Token ID** del paso 1 y Enter.

```
npx wrangler secret put TURN_KEY_API_TOKEN
```
pegá el **API Token** del paso 1 y Enter.

```
npx wrangler secret put PROBE_KEY
```
escribí una contraseña inventada por vos (por ejemplo tres palabras juntas). Sirve para que nadie más que vos y tu amigo
pueda pedir credenciales TURN a tu Worker. Esta sí se la pasás a tu amigo, por privado.

(La sintaxis `npx wrangler secret put <KEY>` es la de la documentación:
https://developers.cloudflare.com/workers/wrangler/commands/workers/#secret-put . Los nombres `TURN_KEY_ID` y
`TURN_KEY_API_TOKEN` son los que usa la documentación de TURN.)

Comprobación rápida: abrí `<URL>/info` en el navegador. Tiene que mostrar algo como
`{"colo":"EZE","country":"AR",...}` (`colo` es el código de aeropuerto del PoP de Cloudflare que te atendió).

---

## 3. Prueba en TU PC sola (unos 3 minutos)

```
node probe.mjs --worker <URL> --key <TU PROBE_KEY>
```
Ejemplo: `node probe.mjs --worker https://relay-probe.pepe.workers.dev --key manzanaverdesol`

Qué hace: mide la latencia al Worker; prueba TURN por cada puerto (UDP 3478, UDP 443, UDP 53, TCP 3478, TCP 80,
TLS 5349, TLS 443); y después hace el **hairpin en una sola PC**: pide dos direcciones de relay y manda paquetes de una
a la otra durante 60 s a 68 por segundo y 60 s a 205 por segundo. Esa medición pasa DOS veces por tu tramo PC <-> Cloudflare,
o sea que es aproximadamente lo que vería un jugador que vive al lado tuyo y entra por el mismo PoP.

Si Windows pregunta si permitís a "Node.js" usar la red: para esta prueba no hace falta, podés cancelar.

---

## 4. Prueba con un amigo (por ejemplo vos en Argentina y él en Chile)

A tu amigo le pasás **por privado**: los dos archivos `probe.mjs` y `turn.mjs` (los pone juntos en una carpeta), la
`<URL>` del Worker y la `PROBE_KEY`. Nada más (ni la carpeta entera, ni el TURN key).

1. **Vos (A):**
   ```
   node probe.mjs --worker <URL> --key <PROBE_KEY> --role A
   ```
   Al empezar imprime `Codigo de sala: XXXXX`. Pasale ese código de 5 caracteres a tu amigo.
2. **Tu amigo (B)**, en su PC, en la carpeta donde puso los dos archivos:
   ```
   node probe.mjs --worker <URL> --key <PROBE_KEY> --role B --room XXXXX
   ```
3. Esperen: los dos se encuentran solos por la sala (hasta 5 minutos de espera). A manda los paquetes, B los devuelve.
   Tarda unos 3 minutos. B tiene que quedar abierto hasta que A termine (B termina solo después).

**Opcional, comparación con conexión directa:** agreguen `--direct` los DOS (A y B). Así también se mide la conexión
directa PC a PC, como la del juego original, y el resumen dice cuánto agrega el relay.
- Para la prueba directa cada PC le pasa a la otra (a través de la sala del Worker) su IP pública y las de su red local:
  es inevitable para una conexión directa. La sala se borra al terminar (y sola a los 20 minutos). Las IP **no** van al
  informe JSON.
- Windows puede preguntar si permitís a "Node.js" usar la red: aceptá solo "Redes privadas".
- Es normal que la directa NO funcione con algunos routers (por eso existe el relay): el informe lo dice y listo.

---

## 5. Qué mandar de vuelta

**Solo** los archivos `probe_report_....json` que se crean en la carpeta (uno por cada vez que corrés la sonda; en la
prueba con amigo, el de A es el importante y el de B suma su PoP y sus puertos).

Qué contiene el JSON (podés abrirlo con el Bloc de notas antes de mandarlo):
- fecha, versión de la sonda, Node y Windows; el modo (una PC / A / B), el código de sala;
- el PoP de Cloudflare y el **país** de cada PC (de `request.cf`), la latencia HTTP al Worker;
- por cada puerto TURN: si funcionó, cuánto tardó la "allocation", la latencia STUN;
- los resultados del hairpin / relay / directo: paquetes enviados y recibidos, pérdida, ida y vuelta (mínimo, mediana,
  p90, p99, máximo) y jitter.

Qué **no** contiene: ninguna dirección IP (ni la tuya, ni la de tu amigo, ni las de Cloudflare), la dirección del
Worker, la PROBE_KEY, las credenciales TURN ni el TURN key. Los mensajes de la pantalla dicen lo mismo que el JSON.

---

## 6. Si algo sale mal

| lo que dice | qué significa | qué hacer |
|---|---|---|
| `wrong probe key` | la `--key` no coincide con la `PROBE_KEY` que cargaste | revisá mayúsculas; o volvé a hacer `npx wrangler secret put PROBE_KEY` |
| `PROBE_KEY not configured` / `TURN key not configured` | falta cargar ese secreto | paso 2 |
| `key ID or API token not accepted` (`API de Cloudflare respondio 401` o `403`) | el ID o el token TURN están mal copiados, o la cuenta no tiene TURN habilitado | volvé a cargarlos; si sigue, mandá el JSON igual (dice el código) |
| `allocation FALLA` en todos los puertos | TURN no responde desde tu red | mandá el JSON igual (es un resultado) |
| `hairpin: NO funciona` | Cloudflare no deja pasar de un relay a otro | mandá el JSON: es LA respuesta que buscamos |
| `timeout waiting for al jugador B` | B no arrancó o puso otro código | revisen el código de sala y vuelvan a correr los dos |
| pide tarjeta o plan pago | — | **no cargues nada**; captura de pantalla y avisá |

---

## 7. Al terminar

- Las credenciales que entrega el Worker vencen solas en 15 minutos como máximo.
- Si querés dejar todo limpio: en el panel, Realtime -> TURN Server -> borrar la clave `prueba-r0` (corta todas sus
  credenciales al instante), y `npx wrangler delete` borra el Worker. No hace falta para la próxima etapa: se puede
  dejar como está.
- Consumo: cada corrida mueve unos 12 MB de TURN (el plan gratis trae 1.000 GB por mes) y unos cientos de solicitudes al
  Worker y a la sala (el plan gratis trae 100.000 por día).

---

## Detalles técnicos (para el supervisor / los agentes)

- API usada (verificada en la documentación el 2026-11-25):
  `POST https://rtc.live.cloudflare.com/v1/turn/keys/$TURN_KEY_ID/credentials/generate-ice-servers`,
  `Authorization: Bearer $TURN_KEY_API_TOKEN`, `Content-Type: application/json`, cuerpo `{"ttl": <segundos>}`; respuesta
  201 con `iceServers[]` (`urls`, `username`, `credential`).
  https://developers.cloudflare.com/realtime/turn/generate-credentials/
- Puertos: TURN UDP 3478 (alternativo 443/udp), TCP 3478 (alternativo 80/tcp), TLS 5349 (alternativo 443/tcp), host
  `turn.cloudflare.com`, anycast al PoP más cercano. https://developers.cloudflare.com/realtime/turn/ . El 53/udp se
  prueba aparte (marcado "extra"): lo menciona la nota de la página de credenciales y lo usa `net_relay.c`.
- Credenciales hasta 48 h; relay solo IPv4; sin relay TCP (RFC 6062); CreatePermission/ChannelBind rechazados para IP
  privadas; "If both ends of a connection are using Cloudflare Realtime TURN, Cloudflare will be able to control the
  routing and, if possible, route TURN packets through the Cloudflare backbone".
  https://developers.cloudflare.com/realtime/turn/faq/ ; https://developers.cloudflare.com/realtime/turn/rfc-matrix/
- Precio: 1.000 GB/mes gratis compartidos SFU+TURN, después 0,05 USD/GB de salida.
  https://developers.cloudflare.com/realtime/sfu/platform/pricing/
- `request.cf.colo` / `country` / `clientTcpRtt`: https://developers.cloudflare.com/workers/runtime-apis/request/
- Durable Object con SQLite declarado con `exports` (formato actual; `migrations` es el legado):
  https://developers.cloudflare.com/durable-objects/get-started/ y
  https://developers.cloudflare.com/durable-objects/reference/durable-objects-migrations/
- `wrangler login` / `deploy` / `secret put`: https://developers.cloudflare.com/workers/wrangler/commands/general/ y
  https://developers.cloudflare.com/workers/wrangler/commands/workers/
- El hairpin mide ida y vuelta A -> TURN(A) -> TURN(B) -> B -> TURN(B) -> TURN(A) -> A con canales (ChannelData, 4 bytes
  de encabezado). La tasa de 205/s manda 3 paquetes juntos cada 14,64 ms (un blanco del online a 114 %), como el juego.
  Pérdida = sin respuesta 2 s después del último envío.
- Opciones extra: `--seconds N`, `--rates 68,205`, `--size 324`, `--out archivo.json`, `--transports udp:3478,tcp:80`,
  `--http-samples N`, `--wait-peer S`, `--direct-port P`.

### Pruebas locales sin cuenta
- `npm test` (o `node --test test/*.test.mjs`): codec STUN/TURN contra los vectores del RFC 5769, lógica del Worker con
  `fetch` simulado (nunca devuelve ni registra los secretos), sala, estadísticas y el ritmo de envío.
- `test/e2e_coturn.sh`: todo de punta a punta en UN contenedor Docker (`node:22-slim`) con coturn en lugar de
  Cloudflare, `test/mock_turn_api.mjs` en lugar de la API de credenciales y `wrangler dev --local` con secretos falsos.
  `docker run --rm --name bt3-p263-e2e -v <carpeta>:/src:ro node:22-slim bash /src/test/e2e_coturn.sh 10`
