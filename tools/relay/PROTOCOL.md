# Protocolo del punto de encuentro de la sesión de 4 (parte 273, D2)

El Worker `tagteam-relay` (Worker + Durable Objects de Cloudflare) **no lleva tráfico del juego**. Las 4 copias se hablan
directo por UDP (o por TURN de Cloudflare). El punto de encuentro sirve para:
- que se encuentren por un código de 5 caracteres;
- repartir los slots y comprobar la misma versión del juego y la misma huella del disco;
- repartir la clave de sesión, los candidatos de cada copia, las credenciales TURN efímeras y un instante común para los
  golpes de perforación (T0);
- decidir la ruta de cada uno de los 6 enlaces;
- juntar los resultados y avisar al backend de BTLeague;
- (parte C1, opcional) pasarle a cada copia lo que lleva puesto cada slot (cosméticos) y el Zeni que ganó en cada pelea.

Código: `src/worker.js` (rutas y límite por IP), `src/match.js` (la sesión), `src/backend.js`, `src/turn.js`, `src/util.js`,
`src/cosmetics.js` (C1).
Versión del protocolo: **`p: 1`** (C1 no la cambia: todo lo nuevo es opcional, ver sección 9).

## 1. Conexión

| ruta | qué hace |
|---|---|
| `GET /v1/session/new` (WebSocket) | crea un lobby con un código nuevo; quien conecta es el creador (slot 0) |
| `GET /v1/session/<CÓDIGO>` (WebSocket) | se une al lobby, o vuelve a una sesión empezada; el código no distingue mayúsculas, ignora espacios y guiones |
| `GET /v1/time` | `{"serverTime": <ms>}` (opcional) |

- URL de producción: `wss://tagteam-relay.<subdominio>.workers.dev/v1/session/...`; en local:
  `ws://127.0.0.1:8787/v1/session/...`.
- Todos los mensajes son **texto JSON**, uno por trama, con el campo `t` (tipo). No se aceptan tramas binarias.
- `ping` (texto literal, no JSON) → `pong`. Lo contesta Cloudflare **sin despertar** al Durable Object
  (`setWebSocketAutoResponse`). Sugerido: un `ping` solo si la conexión estuvo **60 s sin ningún mensaje**.
- Respuestas HTTP antes de abrir el WebSocket (la conexión no llega a abrirse):
  - `426` no es WebSocket;
  - `400 {"error":"bad_code"}`;
  - `429 {"error":"too_many_lobbies"|"too_many_connections","retryAfterS":n}`;
  - `503 {"error":"busy"}` (no se encontró código libre en 5 intentos).
- Cualquier otro rechazo llega **por el WebSocket** como mensaje `error`, y después el servidor cierra (código 4000).

**Códigos**:
- 5 caracteres del alfabeto `ABCDEFGHJKMNPQRSTUVWXYZ23456789`: sin 0/O ni 1/I/L; 31^5 = 28,6 millones de códigos.
- Cada código es un Durable Object `Match`. Es único mientras exista la sesión o le queden informes por mandar.
- Se libera cuando la sesión se cierra y el backend recibió todo. Un lobby que no se llena vence a los **15 min**.

## 2. Estados de la sesión

```
lobby ──(4 jugadores con "ready")──▶ started ──(close / todos se fueron / enlace imposible / 4 h)──▶ closed
  │                                                                     ▲
  └──(15 min sin llenarse / el creador se va o no saluda)────────────────┘
```

Por jugador: `conectado` → (`gone`: se cortó; tiene 60 s para volver) → `back` o `left`.

## 3. Mensajes del juego al servidor (cuentan en la cuota)

### `hello` (el primero, obligatorio; plazo 30 s)
```json
{"t":"hello","p":1,"token":"<token de sesión del Tag Team>","game":{"version":"0.1.0","fp":"<huella del disco, 16-128 hex>"}}
```
- `token`: el token de acceso del jugador (B2). El servidor lo verifica con `POST /tagteam/ingest/verify-session`.
- Solo pruebas: `"token":"guest"` si el Worker tiene `DEV_ALLOW_GUESTS=1`.
- Volver a una sesión sin pasar por el backend: `{"t":"hello","p":1,"resume":"<rejoin de welcome>","game":{...}}`.
- Volver con el mismo token también sirve: la misma cuenta recupera su slot si ese slot está desconectado.
- `game.version` (`[0-9A-Za-z._-]{1,32}`) y `game.fp` tienen que ser **iguales a los del creador**.
- `version` también tiene que ser ≥ `minGameVersion` del backend.
- **Huella del disco** (`fp`): la define el juego (D5). Propuesta: SHA-256 en hex de los datos del juego que entran en la
  simulación, el mismo valor que `T_FPRINT`.
- `caps` (opcional, parte C1): los mensajes nuevos que entiende esta copia, p. ej. `"caps":["cosmetics","zeni"]`.
  - Arreglo de hasta 8 textos de 1..32 caracteres; si no tiene esa forma: `error bad_message` con `detail:"caps"`.
  - Nombres conocidos: `cosmetics` (mensaje `cosmetics`) y `zeni` (mensaje `zeni`). Los desconocidos se ignoran (un juego
    más nuevo puede saber más que el Worker).
  - Sin `caps` (el juego de hoy) la copia recibe **exactamente lo mismo que antes**. Un `hello` de vuelta (`resume` o el
    mismo token) reemplaza las `caps` de ese slot.

Mientras el backend despierta (Render gratis tarda ~1 min), el servidor manda `wait` y reintenta solo. Espera hasta 90 s,
con esperas de 2, 4, 6... s (tope 15 s).

### `ready` (cuando la copia tiene sus candidatos)
```json
{"t":"ready",
 "cand":[{"k":"host","a":"192.168.1.20:7000"},{"k":"srflx","a":"203.0.113.9:7000"},{"k":"relay","a":"104.30.0.1:50000"}],
 "nat":{"symmetric":false},
 "hideIp":false,
 "cfg":{"rules":7,"delay":2}}
```
- `cand`: hasta 8, solo IPv4 `ip:puerto`.
  - `host` = dirección de la red local (tiene que ser privada);
  - `srflx` = la pública que vio el STUN (tiene que ser pública);
  - `relay` = la reserva TURN propia (hecha con las credenciales de `welcome`).
- `nat.symmetric`: `true` si dos servidores STUN vieron puertos distintos. Sus enlaces arrancan por TURN.
- `hideIp`: el jugador pidió "Ocultar mi IP". Sus 3 enlaces van por TURN de los dos lados y nadie recibe sus direcciones
  reales.
- `cfg`: **solo el slot 0**, objeto libre de hasta 1024 bytes (configuración de la sesión: reglas, delay, ventana). Se
  reparte tal cual en `start`.
- Con los 4 en `ready` y conectados, empieza la sesión.
- Un jugador que vuelve a una sesión empezada manda `ready` otra vez: dispara una ronda nueva de golpes en sus 3 enlaces.

### `links` (después de los golpes y de medir; una vez)
```json
{"t":"links","links":[
  {"peer":1,"direct":{"ok":true,"p50":31,"loss":0},"turn":{"ok":true,"p50":88,"loss":0}},
  {"peer":2,"direct":{"ok":false},"turn":{"ok":true,"p50":95,"loss":0.5}},
  {"peer":3,"direct":{"ok":true,"p50":40,"loss":1}}]}
```
- Lo que midió esta copia en cada camino: RTT p50 en ms y pérdida en % (20 pings por camino, DIRECT_CONNECTION_RECON 3.2).
- Si falta un camino, cuenta como `ok:false`.

### `fight` (solo el slot 0, al empezar cada pelea)
```json
{"t":"fight","n":1,"map":3,"players":[{"slot":0,"team":0,"character":5},{"slot":1,"team":0,"character":12},
 {"slot":2,"team":1,"character":40},{"slot":3,"team":1,"character":52}]}
```
- `n` = 1, 2, 3... en orden. No puede empezar la pelea n+1 sin cerrar la n.
- 4 jugadores, 2 por equipo, `character` 0..160 (id de BT3 del port), `map` 0..255.
- El servidor avisa `live started` al backend.
- Si alguna copia declaró `caps:["cosmetics"]`, el servidor pide al backend los cosméticos de las 4 cuentas de esta
  pelea y manda `cosmetics` (sección 9).

### `result` (cada copia, al terminar cada pelea)
```json
{"t":"result","n":1,"hash":"<hash hex 16-128 del estado final>",
 "r":{"winnerTeam":0,"durationSec":312,"map":3,"desync":false,
      "players":[{"slot":0,"team":0,"character":5,"leftAtFrame":null},{"slot":1,"team":0,"character":12,"leftAtFrame":null},
                 {"slot":2,"team":1,"character":40,"leftAtFrame":18234},{"slot":3,"team":1,"character":52,"leftAtFrame":null}],
      "series":{"bestOf":3,"game":2,"final":false,"winnerTeam":-1},
      "summary":{"kills":3}},
 "links":[{"peer":1,"route":"direct","p50":31,"p90":38,"loss":0.2,"secDirect":300,"secTurn":12,"switches":1}]}
```
Para el agente del juego, con precisión:
- `hash`: el digest del estado de la simulación al final de la pelea (el mismo que ya comparan las copias), en hex.
  Tiene que salir **igual en las 4 copias** si no hubo desincronización.
- `r`: tiene que ser **idéntico en las 4 copias**.
  - El servidor lo normaliza (claves ordenadas) y compara su SHA-256.
  - No pongas en `r` nada local de la copia: ni tu slot, ni tiempos de reloj, ni rollbacks propios.
  - `winnerTeam`: 0, 1 o -1 (sin resultado). `durationSec`: 0..7200.
  - `leftAtFrame`: el cuadro en que ese jugador se fue (la CPU tomó su luchador), o `null`.
  - `desync`: `true` si la copia vio desacuerdo de digest durante la pelea.
  - `series`: opcional, la serie al mejor de 3. Lo mismo que acepta el backend: `bestOf` 1 o 3, `game` 1..3 (1 si
    `bestOf` es 1), `final` booleano, `winnerTeam` 0/1/-1 u omitido. Si no: `error bad_result` con `detail:"series"`.
  - `summary`: opcional, el resumen G1, con las reglas de TAGTEAM_API.md, que el servidor comprueba igual que el backend:
    objeto, hasta 4096 bytes en UTF-8, contenedores hasta profundidad 3 (el objeto raíz es la 0), hasta 200 claves en
    total, claves `[A-Za-z0-9_]{1,32}`, textos ≤ 200, arreglos ≤ 64, números finitos. Si no: `error bad_result` con
    `detail:"summary"` (el backend rechazaría la partida entera con 400).
- `links`: **es local de cada copia y va fuera de `r`**. Por cada uno de sus 3 enlaces:
  - `route`: la ruta final;
  - `p50`/`p90`: RTT en ms;
  - `loss`: pérdida en %;
  - `secDirect`/`secTurn`: segundos en cada ruta;
  - `switches`: cambios de ruta.
- Un `result` repetido para la misma pelea se ignora.

### `leave` (el jugador se va a propósito)
```json
{"t":"leave","frame":18234}
```
- Los demás reciben `peer` con `state:"left"`.
- Si había pelea, el backend recibe un reporte de abandono.
- En el lobby, si se va el creador, se cierra el lobby; si se va otro, su slot queda libre.

### `close` (solo el slot 0)
`{"t":"close"}`: cierre limpio. Todos reciben `closed` con `reason:"host_closed"`.

### `turn`
`{"t":"turn"}`: credenciales TURN nuevas. Como mucho una cada 10 min; si no, devuelve las mismas. Normalmente no hace
falta: duran toda la sesión (4 h + 10 min).

## 4. Mensajes del servidor al juego (no cuentan en la cuota)

| `t` | cuándo | campos |
|---|---|---|
| `wait` | el backend no contesta todavía | `reason:"backend"`, `attempt`, `retryInMs` |
| `welcome` | `hello` aceptado | `code`, `slot`, `nick`, `sessionId`, `rejoin` (secreto para volver), `serverTime`, `lobbyExpiresInS`, `host:{version,fp}`, `players` (lista), `turn` (`{username, credential, urls:["turn:...?transport=udp"], stun, ttl, expiresAt}` o `null`), `limits`; si vuelve a una sesión empezada, además `session` (como `start` pero sin T0) |
| `roster` | cambia la lista del lobby | `players:[{slot,nick,ready,connected,left}]` |
| `start` | están los 4 listos | ver abajo |
| `punch` | otra ronda de golpes (alguien volvió, o un enlace falló) | `t0`, `t0In`, `serverTime`, `peers:[...]` (solo los enlaces afectados) |
| `route` | los dos extremos de un enlace informaron | `peer`, `route:"direct"|"turn"`, `mode`, `relayOf` |
| `fight` | el slot 0 empezó la pelea n | `n` |
| `fightDone` | resultado cerrado | `n`, `status:"ok"|"mismatch"|"single"`, `reporters` |
| `peer` | otro jugador se cortó, volvió o se fue | `slot`, `state:"gone"|"back"|"left"`, `backWithinS` / `frame` |
| `turn` | respuesta a `turn` | `turn`, `renewed` |
| `closed` | fin de la sesión | `reason` (`host_closed`, `host_left`, `everyone_left`, `lobby_expired`, `session_expired`, `abandoned`, `link_failed` + `slots`, `host_missing`) |
| `error` | rechazo; si es fatal, el servidor cierra después | `code` y a veces `detail`, `need`, `minGameVersion`, `message` |
| `cosmetics` | (C1, solo con `caps` `cosmetics`) después de cada `fight`: 4 mensajes, uno por slot | ver sección 9 |
| `zeni` | (C1, solo con `caps` `zeni`) cuando el backend recibió el resultado de una pelea | ver sección 9 |

### `start` (uno distinto para cada jugador)
```json
{"t":"start","slot":2,"sessionId":"cf-5ppcb3bnjrdv","sid32":"9a3f01c2","key":"<32 hex = 16 bytes>",
 "cfg":{"rules":7,"delay":2},"turnOnly":false,"serverTime":1764104400000,"t0":1764104401500,"t0In":1500,
 "peers":[{"slot":0,"nick":"Kakaroto_99","cand":[{"k":"srflx","a":"203.0.113.9:7000"},{"k":"relay","a":"104.30.0.1:50000"}],
           "peer":0,"try":"direct","mode":"b","relayOf":0,"route":null}, ...]}
```
- `key` y `sid32`: la clave de 16 bytes para el MAC de cada paquete UDP y el id de sesión de 4 bytes (recon 2.2 punto 5).
- **Instante de los golpes**: el servidor manda "dentro de `t0In` ms" y su reloj (`serverTime`).
  - La copia calcula su T0 local = hora local al recibir `start` + `t0In` − RTT/2, con el RTT medido entre su `hello` y su
    `welcome`.
  - Así no depende de que los relojes de las PCs coincidan.
  - `t0` es el mismo instante en la hora del servidor, para quien ya calcula la diferencia de reloj contra el servicio.
- `peers[].cand` (lo que esta copia puede saber de cada par):
  - normal: `srflx` + `relay`, más `host` solo si los dos llegaron desde **la misma IP pública** (mismo router);
  - con solo-TURN o "Ocultar mi IP": **solo `relay`**.
- `try`: `"direct"` (golpear a todos los candidatos desde T0, cada 50 ms, ~5 s) o `"turn"` (ir directo a TURN: solo-TURN,
  "Ocultar mi IP" o NAT simétrico).
- `mode`: `"b"` = TURN de un lado, el de `relayOf`: el otro manda desde su IP real a la reserva de `relayOf`, y
  `relayOf` le da permiso. `"a"` = TURN de los dos lados (`relayOf:"both"`).

## 5. Reglas que aplica el servidor

**Ruta de cada enlace** (al recibir los `links` de los dos extremos; vale lo peor de las dos vistas):
1. Con solo-TURN o "Ocultar mi IP" en el enlace: `turn` si TURN anduvo en los dos lados.
2. Directa y TURN andan: **directa**, salvo que `p50 directa > p50 TURN + 10 ms` o `pérdida directa > pérdida TURN + 2`
   puntos → `turn`.
3. Solo una anda: esa.
4. Ninguna: una ronda más de golpes (`punch`, directo a TURN). Si vuelve a fallar, la sesión se cierra con
   `closed {reason:"link_failed", slots:[a,b]}`.

El cambio de ruta en plena pelea lo deciden las copias (histéresis de la recon 3.2; solo directa → TURN) y lo informan en
`result.links`.

**Reglas del backend** (`GET /tagteam/public/status`, caché de 30 s por instancia; si el backend no contesta, sirve una
copia de hasta 10 min):
- `enabled:false` (o 404) → `error tagteam_off`;
- `maintenance` → `error maintenance` con `message`;
- versión < `minGameVersion` → `error version_too_old`;
- `turnOnly` → se toma **al empezar la sesión**: solo candidatos `relay`, modo `a`, ruta `turn`. La variable del Worker
  `FORCE_TURN_ONLY=1` hace lo mismo sin depender del backend.

**Resultado de cada pelea**:
- Se cierra cuando informaron todas las copias conectadas que no se fueron, o 60 s después del primer `result`.
- Las copias se comparan:
  - `ok` = al menos 2 copias, todas con el mismo `r` y el mismo `hash`, y ninguna con `desync`;
  - `mismatch` = algo difiere;
  - `single` = informó una sola copia (nadie la controla).
- Con `ok` se manda el ganador.
- Con `mismatch` o `single`: `winnerTeam:-1`, y el backend lo guarda sin resultado.
  - `mismatch` lleva `flags` (`resultMismatch` si `r` difiere, `hashMismatch` si el hash difiere, `desync`): el backend
    crea una "partida con problemas".
  - Se manda el `r` de la mayoría y los hashes de todas las copias.

## 6. Informes al backend

Todos con `X-TagTeam-Key`. Se guardan en el almacenamiento del Durable Object (`ob:<id>`) antes de mandarse y se reintentan
con una alarma:
- esperas de 5, 10, 20... s, con tope de 10 min;
- 48 h como máximo;
- error de red, 5xx o 429 → se reintenta; otro 4xx → se descarta (regla del contrato);
- excepción: **401** (el backend no aceptó la `X-TagTeam-Key` del Worker; las rutas de ingesta no dan 401 por otra cosa)
  → se reintenta, para no perder informes mientras las dos copias de la clave no coinciden;
- se mandan en el orden en que se encolaron (no en el orden de las claves);
- el `live ended` de una pelea cuyo `live started` todavía no salió borra ese `started` (si no, podía llegar después del
  `ended` y dejar una pelea "fantasma" en el panel durante 30 min);
- los pedidos al backend van **fuera del candado de la sesión**: un backend dormido (Render gratis, hasta 20 s por
  pedido) no frena los mensajes de los jugadores; el primer informe que hay que reintentar corta la ronda y los demás
  esperan al mismo momento;
- el id repetido no se encola dos veces.

Respuestas del backend real que el servidor distingue (TAGTEAM_API.md; bto-back 568c0bf):
- `verify-session` 401 con `message` "Clave de ingesta inválida" → `error server_not_configured` (no es culpa del
  jugador); 401 "Sesión inválida o revocada" → `error bad_session`. Una cuenta baneada tiene las sesiones revocadas:
  normalmente llega `bad_session` (el juego lo ve como sesión inválida, y al refrescar recibe 403 `banned`); si el
  backend contesta `banned:true`, `error banned`.
- La clave se manda sin espacios ni saltos de línea al principio o al final (el backend recorta la suya).

| id | ruta | cuándo | cuerpo |
|---|---|---|---|
| `live:<matchId>:started` | `/tagteam/ingest/live` | `fight` | `{matchId, state:"started", mode:"casual", casualKind:"lobby", map, players:[{accountId,slot,team,character}], route}` |
| `match:<matchId>` | `/tagteam/ingest/match` | pelea cerrada | contrato completo: `players[].ip` = IP con que el jugador llegó al Worker; `gameVersion` = la del lobby; `flags`, `hashes`, `series`, `summary` |
| `live:<matchId>:ended` | `/tagteam/ingest/live` | pelea cerrada (o sesión cerrada en plena pelea) | `{matchId, state:"ended"}` |
| `lq:<matchId>:<a>-<b>` | `/tagteam/ingest/link-quality` | pelea cerrada, hasta 6 | `{accountA, accountB, route, rttMs, lossPct, matchId}`: ruta = la de más segundos en las dos vistas; RTT y pérdida = lo peor de las dos |
| `rep:<matchId>:leave:<cuenta>` | `/tagteam/ingest/report` | `leave`, corte sin volver en 60 s durante una pelea, o `leftAtFrame` en el resultado | `{source:"game", targetId, matchId, reason:"leave", dedupeKey}` |

Al entregarse `match:<matchId>`, la respuesta del backend (con `zeni[]`, B6) se usa para el mensaje `zeni` (sección 9).

- `matchId` = `<sessionId>-<n>`, por ejemplo `cf-5ppcb3bnjrdv-1` (cumple `[A-Za-z0-9_-]{8,64}`).
- `mode` es siempre `casual` / `lobby`: el lobby por código no da puntos (ONLINE_DECISIONS: "Lobby: no cuenta puntos").
  El ranked vendrá con su emparejador.
- `live.route`:
  - `"direct"` si los 6 enlaces fueron directos, `"turn"` si los 6 fueron por TURN;
  - mezcla: `"mixed"` con `LIVE_ROUTE_MIXED=1` (el backend real lo acepta desde B1; es el valor de `wrangler.toml`), o
    `"turn"` con `LIVE_ROUTE_MIXED=0`.
- El Worker no manda `heartbeat`: una pelea de más de 30 min desaparece sola del panel "en vivo" (vencimiento del
  backend) aunque siga; su resultado llega igual.
- **Sesiones con invitados** (`DEV_ALLOW_GUESTS`): no mandan nada al backend (no tienen cuenta).
- `DEV_LOBBY_RANKED=1` (solo pruebas, parte C1): informa las peleas del lobby como `mode:"ranked"` (sin `casualKind`) para
  probar el Zeni de punta a punta. **Solo vale con un backend local** (`http://127.0.0.1` / `localhost`); con la URL https
  de producción se ignora siempre.
- **Cosméticos (C1)** NO pasan por esta cola: `POST /tagteam/ingest/cosmetics/session` es una lectura con claves dentro,
  no se guarda ni se reintenta más tarde (sección 9).

## 7. Límites y seguridad

| qué | valor |
|---|---|
| mensaje entrante | ≤ 8192 bytes, texto JSON (si no: `too_big` / `bad_message` y se cierra) |
| ritmo por conexión | ≤ 20 mensajes cada 10 s (si no: `rate_limited` y se cierra); el uso normal es ~4-6 por pelea |
| conexiones por sesión | ≤ 8 abiertas a la vez |
| `hello` | dentro de 30 s (más la espera del backend) |
| lobby sin llenar | 15 min; sesión: 4 h; todos desconectados: 5 min; volver tras un corte: 60 s |
| por IP (Durable Object `Gate`) | ≤ 6 lobbies creados por hora; ≤ 40 conexiones cada 10 min |
| candidatos | ≤ 8; IPv4; `host` privada; `srflx`/`relay` públicas; nunca loopback, 0.x ni multicast |
| `cfg` | ≤ 1024 bytes; `summary` ≤ 4096 bytes UTF-8 y las reglas del backend (sección 3, `result`) |
| `caps` (C1) | ≤ 8 textos de ≤ 32 caracteres |
| cosméticos (C1) | 1 pedido al backend por pelea (+1 reintento); como mucho 1 cada 20 s y 40 por sesión; 5 s por intento; mensaje `cosmetics` ≤ 32 KB, ≤ 64 ítems y ≤ 4 mensajes por slot, ≤ 2 archivos por ítem |

Qué protege:
- Nadie se une sin un token válido (o sin el secreto `rejoin` de su propio slot).
- El código sale recién en el `welcome` del creador: nadie se adelanta al creador aunque adivine el código.
- La misma cuenta no ocupa dos slots. Las cuentas baneadas se rechazan.
- Ningún cliente recibe el `accountId` de otro, ni secretos del Worker, ni el token de otro.
- Las direcciones reales se reparten solo a los pares de la misma sesión. Con solo-TURN u "Ocultar mi IP", ni eso.
- Los secretos (`TAGTEAM_INGEST_KEY`, `TURN_KEY_API_TOKEN`) nunca salen en mensajes ni en errores.
- `TURN_API_BASE` solo acepta 127.0.0.1/localhost (pruebas). `TAGTEAM_BACKEND_URL` tiene que ser https (http solo en
  local).
- (C1) Las claves de archivo y las URLs firmadas de los cosméticos solo van a las copias de **la misma sesión**, por su
  WebSocket (TLS); nunca a una copia sin `caps`, nunca a un log, nunca al almacenamiento del Durable Object. Cada copia
  recibe **su propio** Zeni, nunca el de otro. Ningún mensaje nuevo lleva `accountId`, nick ni el motivo de un `ok:false`
  (baneo) de otro jugador. No hay ningún mensaje del juego que pida cosméticos: nadie puede pedir los de otra cuenta ni de
  otra sala; el servidor pide solo las 4 cuentas de su propia sesión, en el `fight` del slot 0.

Qué NO protege:
- La IP de un par en conexión directa: cualquier capturador la ve (recon sección 4).
- Un jugador legítimo que manda un `result` falso: se detecta solo si no coincide con las otras copias.
- El reparto de las 4 copias en dos equipos lo informa el slot 0 (`fight`); el resultado lo confirman las 4.

## 8. Recuento de mensajes por sesión (cuota del plan gratis)

Sesión típica: lobby + 1 pelea + cierre. **Medido** con `client/sim4.mjs` contra `wrangler dev --local`:
- **18 mensajes entrantes**: slot 0 = 6 (`hello`, `ready`, `links`, `fight`, `result`, `close`), los otros 3 = 4 cada uno.
- Cada pelea más de la misma sesión: **+5** (`fight` + 4 `result`).
- Cada vuelta tras un corte: +2 (`hello`, `ready`) +1 `links`.

| concepto | por sesión de 1 pelea | nota |
|---|---|---|
| pedidos al Worker | 4 (las 4 conexiones) | + `GET /v1/time` si se usa |
| pedidos a DO `Match` | 4 conexiones + 18 mensajes + ~3 alarmas ≈ **25** (≈ 8 si vale el 20:1 de los mensajes) | el 20:1 en el tope gratis está [NV] (RELAY_RECON 2.2) |
| pedidos a DO `Gate` | 4 | uno por conexión |
| subpedidos (no cuentan como pedidos) | 4 verify-session + 1-2 status + 4 TURN + 9 ingest (1 match, 2 live, 6 link-quality) | tope de 50 subpedidos por invocación: la alarma manda como mucho 9 juntos |
| filas SQLite escritas | ~40 | tope gratis 100.000/día |
| mensajes salientes | ~40 | no cuentan |

- Con el peor caso (~33 pedidos de DO + 4 de Worker por sesión), una cuenta gratis aguanta **~3.000 sesiones/día** por
  pedidos de DO.
- **`ping`**: si el juego hace ping cada 60 s en silencio, son ~4 por minuto de sesión. Cloudflare los contesta sin
  despertar al objeto. **[NV] si cuentan como pedidos**: medir en R5 con el panel. Si cuentan, se pasa a 1 cada 2 min o a
  ninguno.
- **Parte C1** (medido con `client/sim4.mjs --caps` contra `wrangler dev --local` y el backend real local):
  - mensajes entrantes: **+0** (siguen 18 por sesión de una pelea: los mensajes nuevos son todos del servidor);
  - pedidos al Worker y a los Durable Objects: **+0**;
  - subpedidos al backend: **+1 por pelea** (`/ingest/cosmetics/session`), +1 más solo si el primero falla por red/5xx/429,
    y **0** si ninguna copia declaró `cosmetics` (el juego de hoy). El Zeni no agrega ninguno: viene en la respuesta de
    `/ingest/match`, que ya existía;
  - mensajes salientes: +4 `cosmetics` y +1 `zeni` por copia con `caps` y por pelea (no cuentan en la cuota).

## 9. Cosméticos y Zeni (parte C1; opcionales)

Solo para copias que declararon `caps` en su `hello` (sección 3). El juego de hoy no manda `caps`: no recibe nada de esto
y su sesión no hace ningún pedido nuevo al backend.

### Por qué la capacidad (compatibilidad con el juego de hoy, `port/src/gs/net_relay4.c`)
- Un `t` desconocido se ignora sin error (la cadena de `if` de `on_message` no tiene rama final) y los campos de más
  también. Pero los búferes del WebSocket son de 64 KB: en Windows un mensaje más grande se parte y se pierde; en
  **Linux una trama de más de ~64 KB cierra la conexión**. Además, el juego viejo descartaría claves de archivo que no
  puede usar. Con la capacidad, el juego viejo recibe lo de siempre y nadie paga un pedido al backend que nadie usa.

### `cosmetics` (servidor → juego, uno o más por slot, después de cada `fight`)
Cuándo: en el `fight` del slot 0, el servidor hace **un** pedido `POST /tagteam/ingest/cosmetics/session`
(TAGTEAM_API.md sección 8) con las 4 cuentas y `sessionId` = el `matchId` de la pelea, **sin `characters`**: cada forma de
un personaje (transformaciones, fusión) es otro id de personaje con su propio archivo de modelo, y ni el Worker ni el
contrato saben qué formas tiene cada uno; así llega lo equipado en todos los personajes de cada cuenta. Cada copia con
`caps` `cosmetics` recibe, por cada slot 0..3, uno o más mensajes, después del `fight` (o después de mandar su propio
`fight`, si es el slot 0):

Otro slot, con todo lo necesario para bajar y comprobar sus archivos:
```json
{"t":"cosmetics","n":1,"slot":0,"state":"ok","character":5,"expiresAt":"2026-11-26T21:10:00.000Z",
 "chars":{"5":{"skins":{},"acc":{"head":"<itemId>","face":"<itemId>"}}},
 "items":{"<itemId>":{"itemId":"<itemId>","slug":"c1-hat","type":"accessory","version":1,"skin":null,
   "accessory":{"part":"head","allowChars":null,"denyChars":null},"available":true,
   "files":[{"role":"main","sha256":"<archivo en claro>","size":19072,"sha256Cipher":"<objeto cifrado>","sizeCipher":19088,
             "alg":"AES-256-GCM","iv":"<12 bytes base64>","key":"<32 bytes base64>","url":"https://...r2... | /tagteam/files/c/..."}]}}}
```
El propio slot (lo que el servidor deja ver de él a los otros; sin URL ni clave: sus archivos los saca de
`GET /tagteam/me/cosmetics`):
```json
{"t":"cosmetics","n":1,"slot":2,"self":true,"state":"ok","chars":{...},
 "items":{"<itemId>":{"itemId":"...","slug":"...","type":"accessory","version":1,"available":true,"files":[{"role":"main","sha256":"...","size":19072}]}}}
```
Sin cosméticos (traje base):
```json
{"t":"cosmetics","n":1,"slot":3,"state":"none","why":"account"}
```
- `chars`: por personaje (texto "0".."160"), `skins` (traje base "0".."3" → ítem) y `acc` (parte → ítem). Solo lo que esa
  cuenta lleva puesto **y realmente tiene**, validado por el backend, en TODOS sus personajes (el de la pelea y sus formas
  incluidos). Cada copia aplica lo del personaje que esté en pantalla en cada momento (al transformarse, el de la forma).
- `character`: el personaje que ese slot eligió para esta pelea (del `fight`). Sus ítems van primero.
- `chunk` / `chunks` (solo si un slot no entra en un mensaje de 32 KB): el manifiesto de ese slot va en `chunks` mensajes
  (hasta 4); cada uno es completo en sí (su `chars` apunta solo a sus `items`); el juego junta los `chars` y los `items`
  de todos los de ese `n` y ese `slot`.
- `items`: solo los ítems a los que apunta `chars`, con los campos del contrato y nada más. El servidor comprueba cada
  campo (hashes de 64 hex, tamaños, `AES-256-GCM`, `iv` de 16 caracteres base64, `key` de 44, URL `https://` o
  `/tagteam/files/...`); un archivo que no pasa deja el ítem con `available:false` y sin `files` (traje base para esa pieza).
- URL que empieza con `/tagteam/files/` (backend en modo local, solo pruebas): el juego le antepone el origen de la API
  del backend que ya conoce (el del login). En producción son URLs prefirmadas de R2.
- `expiresAt`: las URLs vencen a los 10 minutos (las claves no cambian). Si una copia no alcanzó a bajar un archivo, en la
  pelea siguiente llega un manifiesto nuevo; hoy no hay forma de pedirlo de nuevo a mitad de pelea.
- `partial:true`: no entró todo (más de 64 ítems, o más de 4 mensajes de 32 KB); faltan ítems (y sus referencias en
  `chars`), nunca los del personaje de la pelea antes que los demás.
- `why` (solo con `state:"none"`): `account` (cuenta desconocida o baneada para el backend: no se dice cuál),
  `unavailable` (el backend no contestó en 5 s dos veces, dio 5xx, 4xx o falta configuración), `rate` (más de un pedido
  cada 20 s o más de 40 en la sesión).
- La pelea **nunca espera** a los cosméticos: el `fight` sale antes; si el backend tarda, los `cosmetics` llegan después
  (o llegan `none`). Una respuesta que llega con la sesión cerrada o con otra pelea empezada se descarta.
- Una copia que vuelve a mitad de pelea no los recibe otra vez (el servidor no guarda la respuesta: tiene claves).

### `zeni` (servidor → juego, uno por pelea)
Cuando la cola de informes entrega `/tagteam/ingest/match` y la respuesta trae `zeni[]` (TAGTEAM_API.md secciones 2 y 7),
cada copia con `caps` `zeni`, **conectada y que no se fue**, recibe SOLO su entrada:
```json
{"t":"zeni","n":1,"applied":true,"delta":180,"capLost":0,"balanceAfter":4380,"breakdown":{"base":100,"perfect":50,"mech":10,"dodge":10,"revive":10}}
```
- `applied` = `zeniApplied` de la respuesta (la pelea dio Zeni). `delta` = lo acreditado de verdad (tope 50.000, piso 0;
  puede ser negativo con la penalización `noRevive`), `capLost` = lo perdido por el tope, `balanceAfter` = saldo después
  (`null` si no hubo movimiento: casual, abandono, cuenta dev), `breakdown` = lo pedido por concepto (`null` si no dio).
- Lobby por código = casual: el backend contesta `applied:false`, `delta:0`, `balanceAfter:null`. El servidor no inventa
  nada: pasa lo que dice el backend.
- Sale **una sola vez**, cuando el informe se entrega (aunque haya hecho falta reintentarlo; puede llegar minutos después
  si el backend estaba dormido). Si la respuesta no trae `zeni[]` (`status:"duplicate"`, backend viejo) o la copia ya se
  fue o la sesión se cerró: no sale nada. Sin reintentos propios.

### Decisiones y huecos del contrato (sección 8 de TAGTEAM_API.md)
- **Un pedido por pelea, no dos.** El contrato propone pedir al armar la sesión y otra vez al cerrar la selección (con
  `characters`). El Worker pide una sola vez por pelea, en el `fight`: 1 subpedido por pelea, y las URLs (10 min) recién
  firmadas cuando empieza la pelea.
- **Formas (transformaciones, fusión) y `characters`.** Filtrar con `characters` = solo el personaje elegido perdería las
  skins y accesorios de sus formas (cada forma es otro id con su propio modelo). El contrato no permite pedir "el
  personaje y sus formas": el backend no tiene la tabla de formas, y `characters` admite como mucho 12 entradas (4
  jugadores × hasta 4+ formas no entra siempre). Por eso el Worker **no filtra**: llega todo lo equipado de cada cuenta,
  con el personaje de la pelea primero, partido en mensajes de 32 KB (hasta 64 ítems por slot). Propuesta de backend (si el
  tamaño llega a molestar): que `characters` acepte `withForms: true` y el backend expanda cada personaje a su cadena de
  formas con una tabla sacada de los datos del juego (la misma que usa la simulación), o subir el tope de 12 a 4 × la
  cadena más larga.
- **El Worker ve las claves en claro.** El contrato hace que el backend le dé al Worker la `key` de cada archivo de los 4
  jugadores, y el Worker la reenvía. No se guarda ni se loguea, pero pasa por la memoria del Worker (y por Cloudflare). Si
  se quiere que el Worker no pueda leerlas, hace falta un cambio de backend; propuesta: que `/ingest/cosmetics/session`
  devuelva, en lugar de las claves, un **ticket firmado** por el backend (cuentas de la sesión + `matchId` + vencimiento
  corto), el Worker lo pase a las 4 copias, y cada copia pida `GET /tagteam/me/cosmetics/session?ticket=...` con su propio
  `Bearer`: el backend comprueba que la cuenta está en el ticket y le da a ella las URLs y claves de los otros 3. Costo:
  4 pedidos más al backend por pelea (desde los juegos, no desde el Worker).
- **Traje base.** `fight` no dice qué traje base (0..3) usa cada luchador; llegan las skins de los 4 trajes y cada copia
  elige `skins["<traje>"]` (lo sabe por la simulación).
- **Sin pedido de nuevo.** No hay mensaje para volver a pedir los cosméticos (URLs vencidas, copia que vuelve a mitad de
  pelea): a propósito, para no abrir un camino de pedidos al backend desde los clientes. Si hace falta, sería un mensaje
  `cosmetics` del juego, una vez por pelea y por slot, con el mismo límite por sesión.
