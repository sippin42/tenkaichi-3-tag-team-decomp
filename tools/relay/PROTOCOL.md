# Protocolo del punto de encuentro de la sesión de 4 (parte 273, D2)

El Worker `tagteam-relay` (Worker + Durable Objects de Cloudflare) **no lleva tráfico del juego**. Las 4 copias se hablan
directo por UDP (o por TURN de Cloudflare). El punto de encuentro sirve para:
- que se encuentren por un código de 5 caracteres;
- repartir los slots y comprobar la misma versión del juego y la misma huella del disco;
- repartir la clave de sesión, los candidatos de cada copia, las credenciales TURN efímeras y un instante común para los
  golpes de perforación (T0);
- decidir la ruta de cada uno de los 6 enlaces;
- juntar los resultados y avisar al backend de BTLeague;
- (parte C1, opcional) pasarle a cada copia lo que lleva puesto cada slot (cosméticos) y el Zeni que ganó en cada pelea;
- (parte W1, rutas nuevas) emparejar ranked y partida rápida (`/v1/hub`) y crear la sala de cada partida con todo fijado
  por el servidor (`/v1/match/<ID>`, sección 10), con grupos por invitación por apodo (sección 11, W1b).

Código: `src/worker.js` (rutas y límite por IP), `src/match.js` (la sesión), `src/backend.js`, `src/turn.js`, `src/util.js`,
`src/cosmetics.js` (C1), `src/hub.js` + `src/mm.js` + `src/ranked_history.mjs` (W1).
Versión del protocolo: **`p: 1`** (C1 y W1 no la cambian: todo lo nuevo es opcional, ver secciones 9 y 10).

## 1. Conexión

| ruta | qué hace |
|---|---|
| `GET /v1/session/new` (WebSocket) | crea un lobby con un código nuevo; quien conecta es el creador (slot 0) |
| `GET /v1/session/<CÓDIGO>` (WebSocket) | se une al lobby, o vuelve a una sesión empezada; el código no distingue mayúsculas, ignora espacios y guiones |
| `GET /v1/time` | `{"serverTime": <ms>}` (opcional) |
| `GET /v1/hub`, `GET /v1/match/<ID>` | (W1) el emparejador y sus salas: sección 10 |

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
- Invitados (parte menus12): `"token":"guest"` = un jugador SIN cuenta, en la Lobby por código y en la partida rápida del Hub (sección 16). Antes era solo de pruebas (`DEV_ALLOW_GUESTS=1`).
- Volver a una sesión sin pasar por el backend: `{"t":"hello","p":1,"resume":"<rejoin de welcome>","game":{...}}`.
- Volver con el mismo token también sirve: la misma cuenta recupera su slot si ese slot está desconectado.
- `game.version` (`[0-9A-Za-z._-]{1,32}`) y `game.fp` tienen que ser **iguales a los del creador**.
- `version` también tiene que ser ≥ `minGameVersion` del backend.
- **Huella del disco** (`fp`): la define el juego (D5). Propuesta: SHA-256 en hex de los datos del juego que entran en la
  simulación, el mismo valor que `T_FPRINT`.
- `caps` (opcional, parte C1): los mensajes nuevos que entiende esta copia, p. ej. `"caps":["cosmetics","zeni"]`.
  - Arreglo de hasta 8 textos de 1..32 caracteres; si no tiene esa forma: `error bad_message` con `detail:"caps"`.
  - Nombres conocidos: `cosmetics` (mensaje `cosmetics`), `zeni` (mensaje `zeni`), `mm` (sección 10) y `tags` (parte C-T:
    reglas de las etiquetas en `start`, sección 13). Los desconocidos se ignoran (un juego más nuevo puede saber más que
    el Worker).
  - Sin `caps` (el juego de hoy) la copia recibe **exactamente lo mismo que antes**. Un `hello` de vuelta (`resume` o el
    mismo token) reemplaza las `caps` de ese slot.
- `pch` (opcional, **antitrampas14, A7**; también en el `hello` del Hub): el PC id **hasheado** por el juego (64 hex,
  sha256 de un id de la máquina; nunca el id crudo). El Worker lo pasa en `verify-session` (`pc`) solo si el backend
  anunció `integrity` (sección 22); un PC baneado por el admin = `error banned`. Mal formado: se ignora. Un juego sin
  `pch` entra igual que siempre. No reemplaza a `pc` (el id aleatorio de la sala, sección 16).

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
- (fixd13) `n` es el de la **sesión**: el juego cuenta desde 1 en cada sesión, también en la sesión siguiente de la
  misma sala por código ("volver a la sala"). La sala lleva una sola cuenta para el `matchId` (`<sessionId>-<N>`, que no
  se repite): N = `n` + las peleas de las sesiones anteriores de la sala (`fightBase`). Todo lo que va al juego (`fight`,
  `fightDone`, `cosmetics`, `zeni`, `streak`, `error.expect`) lleva el `n` de la sesión. Antes la sala esperaba N+1 después
  de una sesión con N peleas cerradas y rechazaba todas las peleas de las sesiones siguientes (`bad_fight_number`,
  `no_such_fight`). Una pelea empezada y no cerrada al volver a la sala gasta su número (y se manda su `live ended`).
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
| `cosmetics` | (C1, solo con `caps` `cosmetics`) al empezar la sesión y al cerrarse cada pelea (C1b, `early:true`), o después del `fight` si ese ya no está fresco: 4 mensajes (o más, en trozos), uno por slot | ver sección 9 |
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
- `tags` (parte C-T, solo a copias con `caps` `tags`, y solo si el Worker tiene una tabla): reglas de las etiquetas de fin
  de partida, congeladas para toda la sesión, en forma compacta (sección 13). Sin `tags` la copia usa la tabla de su build.
  Va igual en `welcome.session` cuando una copia vuelve a una sesión empezada.
- `looks` (parte fixb13, solo a copias con `caps` `looks`): `[{slot, c, cos, dmg}]`, el favorito guardado de cada lugar
  que juega tal como lo mandó su `hello` (`"look":{"c":0..160,"cos":0..3,"dmg":bool}`; otro valor o sin `look` = ese lugar
  no figura). La misma lista a las 4 copias, congelada al empezar la sesión (va igual en `welcome.session` y, para un
  espectador con la capacidad, en `feedStart`): el selector arranca el cursor de cada jugador en su favorito y, al elegirlo,
  en su traje y versión dañada (los cursores son estado del juego: todas las copias parten de los mismos datos).
  Parte mapafav14: el `look` puede traer además `"map":0..34`, el mapa favorito que ese jugador quiere PRESELECCIONADO en la
  votación de mapas (Perfil, Cuadrado; una opción de su PC, no va a BTLeague): el cursor de mapa de su lugar arranca ahí
  (no vota solo). Con `map`, `c` puede ser -1 (sin personaje favorito): `{c:-1, cos:0, dmg:false, map}`. Sin `map` válido la
  entrada es exactamente la de fixb13 (sin la clave `map`: un juego viejo recibe lo mismo de antes).
- `seed` (parte fixb13b, a todas las copias; también en `welcome.session` y en `feedStart`): número entero 1..2^32-1, nuevo
  en cada sesión (cada `start`, también después de volver a la sala). El juego siembra con él sus generadores al arrancar
  la sesión (el "Aleatorio" de mapa, personaje y música; antes toda sesión de 4 sacaba lo mismo). Sin `seed` (un Worker
  viejo) el juego usa un hash del `sessionId`.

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
- Se cierra cuando informaron todas las copias conectadas que no se fueron, o 60 s después del primer `result`
  (**antitrampas14, A3**: con `integrity.resultWaitBothTeams` del backend, los 60 s arrancan recién con informes de los dos
  equipos; ver sección 22).
- Las copias se comparan (**antitrampas14, A2**: con `integrity.majority`, una mayoría estricta vale; sección 22):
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
| `match:<matchId>` | `/tagteam/ingest/match` | pelea cerrada | contrato completo: `players[].ip` = IP con que el jugador llegó al Worker; `gameVersion` = la del lobby; `flags`, `hashes`, `series`, `summary`; `tagsVersion` (C-T, sección 13) si la sesión tiene reglas de etiquetas |
| `live:<matchId>:ended` | `/tagteam/ingest/live` | pelea cerrada (o sesión cerrada en plena pelea) | `{matchId, state:"ended"}` |
| `lq:<matchId>:<a>-<b>` | `/tagteam/ingest/link-quality` | pelea cerrada, hasta 6 | `{accountA, accountB, route, rttMs, lossPct, matchId}`: ruta = la de más segundos en las dos vistas; RTT y pérdida = lo peor de las dos |
| `rep:<matchId>:leave:<cuenta>` | `/tagteam/ingest/report` | `leave`, corte sin volver en 60 s durante una pelea, o `leftAtFrame` en el resultado | `{source:"game", targetId, matchId, reason:"leave", dedupeKey}` |
| `rep:<matchId>:p:<reporter>:<target>` | `/tagteam/ingest/report` | (parte reportes13) un jugador reporta a otro de la sesión (sección 19) | `{source:"player", reporterId, targetId, matchId?, reason, text, dedupeKey}` |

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
| ritmo por conexión | ≤ 20 mensajes cada 10 s (si no: `rate_limited` y se cierra); el uso normal es ~4-6 por pelea; el `chat` (sección 20) y el `feed` (sección 16) tienen topes propios y no cuentan acá |
| conexiones por sesión | ≤ 8 abiertas a la vez |
| `hello` | dentro de 30 s (más la espera del backend) |
| lobby sin llenar | 15 min; sesión: 4 h; todos desconectados: 5 min; volver tras un corte: 60 s |
| por IP (Durable Object `Gate`) | ≤ 30 lobbies creados por hora (limites13, dueño 2026-12-02; antes 6); ≤ 40 conexiones cada 10 min |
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
- En una sala por código, el reparto de las 4 copias en dos equipos lo informa el slot 0 (`fight`); el resultado lo
  confirman las 4. (En una sala del emparejador los equipos son del servidor: sección 10.)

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
- Ids de ítem: 24 hex (el Worker los pasa en minúsculas) o, para un **par de muñecas** (TAGTEAM_API.md sección 8 "Par de
  muñecas"), el id del par con `:L` (entrada de la muñeca izquierda: `accessory.part` `wrist_left`, el `.bt3acc` izquierdo)
  o `:R` (`wrist_right`, el derecho), el sufijo SIEMPRE en mayúscula tal cual (`:l`, `:X` o cualquier otra cosa = no es un
  id). En `chars.<pj>.acc`, `wrist_left` apunta a `"<id>:L"` y `wrist_right` a `"<id>:R"` (una mano puesta = una entrada y
  un archivo; las dos = dos). El servidor descarta una entrada con sufijo que no sea accesorio de esa muñeca o cuyo
  `pairOf` no sea el id del par, y una referencia a una mano del par desde otra ranura o como skin. `pairOf` (el id real,
  para equipar) NO se pasa a las copias: el juego dibuja por la clave de la entrada.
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

### `cosmetics` ANTES del cierre de la selección (parte C1b)
Con la regla del dueño 489-3 (la skin de un rival que no está cuando la pelea carga = traje base TODA la pelea), el
`cosmetics` del `fight` llega tarde para la pelea en curso: la primera pelea de cada sesión salía siempre con trajes base.
Por eso el servidor hace el mismo pedido ANTES:
- **al empezar la sesión** (los 4 `ready`: sale el `start`), para la pelea `nextFight` (1);
- **al cerrarse cada pelea** (`fightDone` n), para la n+1 (en una sala ranked del emparejador, no más allá de `maxFights`).
Cada mensaje lleva además `"early":true` (mismo formato, mismos topes y trozos; `character` = el de la pelea anterior de
ese slot, o `null` antes de la primera). Sin filtro por personaje (como C1), así que cada copia tiene lo que llevan los otros
3 en TODOS sus personajes antes de que nadie elija, y lo baja mientras se perfora y se elige (los archivos cifrados quedan en
su caché de disco para las sesiones siguientes).
- Si ese manifiesto sigue fresco cuando sale el `fight` (`COSM_LIMITS.EARLY_FRESH_MS` = 6 min; las URLs viven 10), **el
  `fight` no hace pedido** ni manda nada; si no (una selección larga), hace el suyo como en C1 (URLs nuevas).
- (fixd13) Los 40 pedidos son por **sesión** (se reinician al empezar cada sesión de la sala); los 20 s entre dos pedidos
  siguen valiendo entre sesiones, salvo para el pedido del **comienzo de una sesión**, que sale siempre en el momento
  (fixd13b, el dueño: las skins al instante; como mucho 1 pedido más por sesión, cuenta en los 40 y los siguientes
  respetan sus 20 s después de él). El juego olvida los manifiestos de la sesión anterior al empezar una nueva: antes,
  volver a la sala y empezar otra sesión enseguida dejaba esa sesión sin skins en el selector ni en su primera pelea.
- Los topes son los mismos (1 pedido cada 20 s, 40 por sesión). Un pedido anticipado que el tope no deja, o que el backend no
  contesta, **no manda nada** (ningún `none`): las copias se quedan con el manifiesto anterior de la sesión (o con nada) y el
  `fight` prueba; un pedido anticipado fallido no frena 20 s al del `fight` (sí cuenta en los 40).
- El juego (part T4): `none` con `why` `rate` o `unavailable` NO borra lo que ese slot llevaba según el manifiesto anterior
  de la sesión (las claves no cambian y lo bajado está en la caché); `account` sí.
- `COSM_EARLY=0` (variable del Worker) lo apaga: C1 tal cual.
- Costo: pedidos al backend por sesión = peleas + 1 como mucho (el anticipado después de la última pelea, que no se usa si la
  sesión se cierra enseguida), en lugar de peleas; mensajes entrantes +0; salientes +4..16 por copia con `caps` y por pedido.
- Pruebas: `test/c1b.test.mjs` (8); las de C1 (`test/c1.test.mjs`) corren con `COSM_EARLY=0` (prueban el pedido del
  `fight`). Tamaños medidos ahí: el manifiesto más denso (64 ítems, listas de 20 personajes) = 2 mensajes, el peor de 3.480
  tokens / 32.426 bytes (el lector del juego, `net_relay4.c` `JTOKS`, ahora 4.096); un vestuario completo con URLs de R2 =
  402 tokens / 8.278 bytes.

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

### `points` (servidor → juego; parte puntos15, solo Ranked)
Los puntos de Ranked de una pelea, a las MISMAS copias que reciben `zeni` (con `caps` `zeni`, conectadas, que no se
fueron), junto con él; sin capacidad propia (un juego sin esta parte saltea el tipo desconocido):
```json
{"t":"points","n":1,"applied":true,"delta":-280,"after":4720}
{"t":"points","n":2,"applied":false,"reason":"no_result"}
```
- `delta` / `after` = `pointsDelta` / `pointsAfter` de SU entrada en `players[]` de la respuesta de `/ingest/match`;
  `applied:false` = `pointsApplied:false` con su `skippedReason` (sin resultado, problema, tope, dev...). Quick / sala: nada.
  Respuesta `duplicate`: nada.
- **Rendición** (`leave` con `why:3`, sala Ranked del emparejador, pelea en curso): antes de cerrar el socket de esa
  copia, el servidor pregunta `POST /tagteam/ingest/surrender-preview` (una vez, 2,5 s de tope, sin reintento) y le manda
  `{"t":"points","n":1,"preview":true,"applied":true,"delta":-280,"after":4720,"before":5000}`. Backend viejo (404),
  sin respuesta o `applied:false`: no sale nada (el `leave` sigue igual). El resultado real de esa pelea no le llega por
  acá (ya se fue): el juego lo toma de su perfil (`/auth/me`).

### Decisiones y huecos del contrato (sección 8 de TAGTEAM_API.md)
- **Un pedido por pelea, no dos.** El contrato propone pedir al armar la sesión y otra vez al cerrar la selección (con
  `characters`). El Worker pide una sola vez por pelea: desde C1b, ANTES de su selección (al empezar la sesión / al cerrarse
  la pelea anterior) y, solo si ese ya no está fresco, en el `fight` (ver "`cosmetics` ANTES del cierre de la selección").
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

## 10. Emparejador: ranked y partida rápida (parte W1; opcional, nada cambia para el juego de hoy)

Diseño: `tagteam_pc_port/MATCHMAKER_RECON.md` (secciones 4-5 y "Parte W1"). Código: `src/hub.js` (Durable Object `Hub`,
**una sola instancia global** `idFromName("hub:v1")`), `src/mm.js` (reglas puras: ventana, letra, latencia estimada, los
dos planificadores), `src/ranked_history.mjs` (historiales, copiado tal cual de `tagteam_pc_port/ranked_history`) y el
modo "sala del emparejador" de `src/match.js`.

### Compatibilidad
- Rutas **nuevas**: el juego de hoy (y p297) no las conoce. Las salas por código (`/v1/session/...`) siguen idénticas:
  sin `pass`, sin bloque `mm`, mismo `cfg` del slot 0, mismo informe `casual / lobby`; `abort` en una sala por código =
  `error not_mm` (no fatal).
- Protocolo: sigue **`p: 1`**. Todo lo nuevo son mensajes nuevos o campos opcionales:
  - `hello` puede declarar `"caps":["mm"]` (reconocido; en el Hub y en la sala del emparejador no hace falta: entrar con
    `pass` ya implica la capacidad);
  - `leave` puede llevar `why` (1..4, ver abajo); un juego viejo no lo manda y nada cambia.
- En una sala del emparejador todas las copias vienen del Hub (tienen `pass`), así que todas son "nuevas": ahí sí se mandan
  `start.mm`, `closed` con razones nuevas y `abortSeen`.

### Rutas
| ruta | qué hace |
|---|---|
| `GET /v1/hub` (WebSocket) | el emparejador. Límite por IP (DO `Gate`, tipo `hub`): **30 conexiones cada 10 min** |
| `GET /v1/match/<ID>` (WebSocket) | una sala que creó el Hub; `ID` = 32 hex (no se escribe a mano: llega en `matched.url`) |
| `GET /v1/hub/stats` | contadores del Hub (sin datos de cuentas) solo con `DEV_HUB_STATS=1` (pruebas); si no, 404 |
| `GET /v1/hub/admin/queue` | (parte Q) foto de solo lectura de la cola para el panel de admin; exige `X-TagTeam-Key` (sección 12) |

- El Worker le pasa al Hub la ubicación que da Cloudflare (`request.cf.latitude/longitude`) redondeada a 1 grado en
  `x-tt-geo`; un `x-tt-geo` que mande el cliente se borra. Se usa solo para estimar latencia mientras dura la búsqueda.
- Nadie puede llegar desde afuera a las rutas internas: el Worker solo reenvía `/connect` al Hub y `/join` a la sala;
  `POST /mm-create` (Hub → sala) y `POST /outcome` (sala → Hub) son pedidos entre Durable Objects.
- `ping` → `pong` en el Hub también lo contesta Cloudflare sin despertar al objeto.

### Juego → Hub
Mismas reglas que una sala: texto JSON con `t`, ≤ 4096 bytes, ≤ 20 mensajes cada 10 s por conexión (si no, `error` fatal).
| `t` | campos | notas |
|---|---|---|
| `hello` | `p:1`, `token`, `game:{version, fp}`, `caps` opcional | como en una sala: `verify-session`, reglas de `/public/status` (mantenimiento, versión mínima, Tag Team apagado), espera al backend dormido con `wait` hasta 90 s. Después `mm/profile` de la cuenta y la configuración (`mm/config`, caché 60 s). Plazo: 30 s. La misma cuenta conectada de nuevo **reemplaza** el socket viejo (se cierra con 4001 `replaced`) y conserva su búsqueda |
| `search` | `mode:"ranked"\|"quick"`, `prefs:{rank:"similar"\|"higher"\|"any", conn:"best"\|"good"\|"any", nm:"any"\|"on"\|"off"}` | todos opcionales salvo `mode` (por defecto `similar`, `any`, `any`). `nm` solo cuenta en quick (ranked es siempre New mechanics ON). En grupo lo manda **el líder** y la búsqueda es de las 2 cuentas |
| `cancel` | — | sale de la cola (en "Match found" cuenta como no aceptar) |
| `accept` / `decline` | `key` (de `found`) | aceptar con X dentro de `acceptInS` (10 s) |
| `party` | `op:"create"` / `op:"join", code` / `op:"leave"` | grupo de 2 amigos (ver "Grupos") |
| `invite` / `inviteReply` / `inviteCancel` | sección 11 | (W1b) invitación a un grupo por apodo |

Límites: **6 `search` por minuto por cuenta**, **3 s entre `cancel` y el siguiente `search`**, una cuenta en una sola
búsqueda (`already_searching`). Un jugador que se corta mientras busca conserva la búsqueda **20 s**.

### Hub → juego
| `t` | cuándo | campos |
|---|---|---|
| `wait` | backend despertando | como en una sala |
| `queueCounts` / `searchFill` | (parte buscando102) solo si el `hello` dijo `"qc"` | ver "Cuántos buscan" abajo |
| `welcome` | `hello` aceptado | (`qc:true` solo si el `hello` dijo `"qc"`, parte buscando102) `nick`, `serverTime`, `me:{points, rank, letter, rankedPlayedSeason, dev, cooldownUntil}`, `ranked:{enabled, why?}` (`why`: `ranked_off`, `backend_unavailable`, `guest`), `quick:{enabled}`, `cfg:{acceptS, windows, suggestQuickS, maxFights, connMs}` (`maxFights` acá = el tope de **ranked**; quick no tiene tope), `limits`. Si ya tenía búsqueda o grupo: además `queued`/`found` y `party` |
| `party` | cambia el grupo | `code` (o `null` = sin grupo), `leader`, `members:[{nick, leader}]`, `why?` (`partner_left`, `partner_gone`) |
| `queued` | búsqueda aceptada y en cada escalón de la ventana (ranked) | `mode`, `nm` (quick), `since` (hora del servidor en que empezó a esperar), `waitS`, `window` (puntos; `null` = sin límite), `group` |
| `suggest` | ranked, a los 300 s | `quick:true`, `waitS` (la búsqueda sigue) |
| `found` | se armó una partida | `key`, `mode`, `nm`, `acceptInS`, `accepted`, `of:4`, `teams:[[{nick, letter}, ...], [...]]` |
| `foundStatus` | alguien aceptó | `key`, `accepted`, `of` |
| `requeued` | volvió a la cola **con su tiempo de espera** | `reason` (`other_not_accepted`, `latency`, `link_failed`, `no_show`, `select_abort`, `select_stall`, `server_busy`), `since`, `waitS` |
| `dropped` | su búsqueda terminó | `reason`: `cancelled`, `not_accepted`, `partner_not_accepted`, `party_left`, `partner_left`, `gone`, `partner_gone` |
| `matched` | aceptaron los 4 | `key`, `url:"/v1/match/<ID>"`, `pass` (32 hex, **un solo uso**), `slot`, `team`, `mode`, `nm`, `rules`, `maxFights` (**solo en ranked**: entero; en quick la clave **no está**) |
| `error` | rechazo | `code`, `fatal:false` cuando el socket sigue abierto: `bad_search`, `search_rate` (+`retryInMs`), `already_searching`, `not_searching`, `not_leader`, `party_incomplete`, `party_version`, `ranked_off`, `quick_off`, `ranked_needs_account`, `ranked_unavailable`, `cooldown` (+`untilS`, `who:"self"\|"partner"`), `group_rank_gap` (+`letters`), `no_such_found`, `party_already`, `no_such_party`, `no_party`, `bad_party`, `unknown_type`, `already_hello`. Fatales (y se cierra): los del `hello` de una sala (`bad_session`, `banned`, `version_too_old`, `maintenance`, `backend_unavailable`...), `hello_first`, `hello_timeout`, `rate_limited`, `too_big`, `bad_message` |

### Colas y reglas (decisiones del dueño, 2026-11-27)
- **Colas que nunca se mezclan**: modo (`ranked`, `quick:on`, `quick:off`), versión del juego, huella del disco (`fp`, la
  de `T_FPRINT`), y **cuentas dev solo con dev** (una búsqueda con alguna cuenta dev es dev). Quick `any` está en las dos
  colas; se prueba primero `on`: si chocan, **gana on**.
- **Ranked** (balance por puntos): ventana = diferencia permitida entre los promedios de los dos equipos según la espera
  del ticket que **menos** esperó: **500 / 1000 / 1500 / 2240 / 4480 / sin límite a los 0 / 10 / 20 / 30 / 60 / 120 s**
  (P2; editable en el backend). Además la dispersión de los 4 ≤ 2 × ventana. `rank:"any"` = sin límite desde el principio;
  `"higher"` = prioridad (no filtro) a rivales con promedio ≥ el propio. Equipos: **4 solos = el mejor con el peor contra
  los dos del medio**; si un historial bloquea ese reparto, el siguiente con menor diferencia; grupo + 2 solos = el grupo
  es un equipo; grupo contra grupo = un reparto.
- **Quick** (P12): **sin balance**, por **orden de llegada** (el que más espera toma a los siguientes que entran); sin
  historiales (ONLINE_RANKED_HISTORY §5) ni penalizaciones; mismas colas, misma conexión elegida.
- **Filtros que nunca se abren**: historiales de rivales y compañeros (ranked; `ranked_history.mjs`: los del backend en el
  perfil + la copia propia del Hub; una sala formada y sin terminar cuenta como "sin resolver"), la conexión elegida
  (`best` 150 ms, `good` 250 ms; el tope de la sala es el más estricto de los 4), los pares incompatibles (10 min tras un
  cierre por latencia), versión / huella / dev.
- **Grupo** (ranked): letra por puntos (P6: también con < 5 ranked, empieza en D; Z solo si el backend lo dice),
  diferencia ≤ 2 rangos (`group_rank_gap`). Quick no tiene esa regla.
- **Ranked exige cuenta** (P7, P9: en la prueba privada todos con cuenta) y el perfil del backend: si el backend no lo da
  (caído, ruta que todavía no existe), ranked no empieza (`ranked_unavailable`) y quick sigue.
- **Aceptar** (P1): 10 s. Quien no acepta (o declina, o cancela) sale de la cola sin perder puntos; en ranked el Hub manda
  `POST /tagteam/ingest/penalty {kind:"accept_miss"}` (cola persistente con reintentos) y **el backend** aplica 3 faltas
  en 15 min = 5 min sin ranked (llega en `cooldownUntil` del perfil: `error cooldown`). Los que aceptaron vuelven a la cola
  delante (conservan `since`).
- **Latencia**: antes de conectar, estimación por ubicación (20 ms + 0,02 ms/km, modelo propio sin medir); al conectar
  vale la medición real (`links`): si el **peor de los 6 enlaces** supera tope + 20 ms, la sala se cierra
  `closed {reason:"latency", worstMs, capMs}` antes del selector, **sin castigo**, y los 4 vuelven a la cola con su tiempo
  (P3; nunca se abre).

### La sala del emparejador (Match "mm:<ID>")
Al aceptar los 4, el Hub crea la sala con todo fijado por el servidor: las 4 cuentas, slots (equipo 0 = slots 0 y 1,
equipo 1 = 2 y 3; el líder del grupo, o el de más puntos, primero), modo, reglas, tope de conexión, `maxFights` (solo ranked) y el
hash de un pase por copia. Después es el protocolo de siempre (`ready`, `start`, `punch`, `links`, `route`, `fight`, `result`,
`leave`) con estas diferencias:
- `hello {p:1, pass, game, caps?}` en lugar de `token`. El pase se gasta al entrar (`pass_used` si se repite,
  `bad_pass` si no existe, `pass_required` sin pase). Para volver tras un corte: `resume` (el `rejoin` de `welcome`), como
  siempre. No llama a `verify-session` ni espera al backend.
- `welcome`, `start` y `session` llevan `mm:{mode, nm, rules, teams:[0,0,1,1], maxFights (solo ranked), fightsDone, nicks}` y
  `cfg` = las reglas del servidor (`rules`: `newMechanics`, `revive`, `fusion`, `fusionSec` 30, `fusionBuffs`,
  `twoVsOneBuffs`, `timeSec` 360). El `cfg` del `ready` del slot 0 se ignora. El juego tiene que usar estas reglas y, si la
  palabra de la malla no coincide, mandar `result.r.desync = true`.
- **`maxFights` (W1d, contrato con el juego)**: en **ranked** es un entero (3: la primera + 2 revanchas); en **quick** la
  clave está **AUSENTE** (no `0`, no `null`) en `matched`, `welcome.mm`, `start.mm` y `session.mm`: quick no tiene tope
  (revanchas ilimitadas, no hay puntos). El juego: si `maxFights` no está, no hay tope; si está, al terminar la pelea
  número `maxFights` no ofrece revancha ni selección de personaje, solo volver al menú online.
- `fight`: los equipos tienen que ser los del servidor (`error bad_fight detail:"teams"`) y, **solo en ranked**,
  `n ≤ maxFights` (3; si no, `error fight_limit`). En quick no hay tope. El backend tampoco deja existir una 4.ª pelea
  ranked de la misma sesión (si llegara, contesta `skippedReason:"fight_limit"` y no suma nada).
- Resultado (`fightDone.status`): `ok` solo si las copias que coinciden incluyen **los dos equipos**. Dos copias del mismo
  equipo **no** alcanzan (`single_team`, sin ganador), salvo que el servidor haya visto irse a los 2 del otro equipo y el
  resultado diga que ganó el equipo que quedó. Equipos del resultado distintos de los del servidor = `mismatch`.
- Cierres sin culpa (vuelven a la cola los que estaban): `no_show` (alguien no entró / no mandó `ready` en 45 s, o se fue
  antes de que se midieran los 6 enlaces; el que faltó no vuelve), `latency`, `link_failed`, `select_stall` (sin pelea 1 a
  los 4 min de `start`).
- **Selector** (antes de la pelea 1), en `closed {reason:"select_abort", slot, why, penalty}`:
  - `abort {n:1, slot, reason:"select_timeout"|"select_back"}` (nuevo, juego → sala): vale si lo manda **el propio
    culpable**, o copias **de los dos equipos** (el compañero del culpable + un rival); mientras no, la copia recibe
    `abortSeen {slot, reason, votes}`. Dos rivales solos no alcanzan.
  - (R5, parte randsel) `select_timeout` antes de la pelea 1: se rechaza (`error abort_too_early`, no cuenta como voto) si
    no pasaron 40 s desde que la sala midió los 6 enlaces (el reloj del selector es de 45 s y arranca después). Aceptado:
    el culpable recibe la penalización EN ESE MOMENTO (una vez: clave de idempotencia; `abortSeen {..., accepted:true}`)
    pero la sala NO se cierra ahí (puede haber más de un culpable; el juego avisa a todos los culpables 1 s después de
    vencer el reloj y hace salir a las 4 copias 3 s más tarde). La primera salida que llega después cierra la sala
    `closed {reason:"select_abort", slot:<primer culpable>, why:"select_timeout", penalty, slots?:[todos si hay más de
    uno]}` sin culpa para nadie más; los culpables quedan fuera de la cola, los demás vuelven.
  - `leave` en el selector (o 60 s cortado ahí) = `select_back` del que se fue. Una copia que ya había denunciado a otro y
    se va no carga con la culpa.
  - En **ranked**: `POST /tagteam/ingest/penalty {accountId, kind:"selector_timeout"|"selector_back", matchRef, idemKey}`
    (cola persistente; el backend resta los 40). En **quick**: sin penalización (`penalty:false`). En los dos casos la sala
    se deshace y los otros 3 vuelven a la cola con su tiempo; el culpable no.
  - Después de la pelea 1 (selector de una revancha) salir no tiene castigo (la revancha es voluntaria) [decisión W1].
- **`leave.why`** (aviso de salida del juego, p284): 1 Find Another Match, 2 Back to Online Menu, 3 **Surrender**, 4
  program closed. En plena pelea: `why 3` = **derrota normal** (no se manda el reporte `leave`; al backend
  `players[].exit:"surrender"`, sin el -100); `why 4` = `exit:"quit"`, 1/2 = `"abandon"`, corte sin volver = `"disconnect"`
  (abandono: reporte `leave` y el -100 del backend). Si una pelea ranked termina **sin resultado válido**, cada uno que se
  fue en plena pelea sin rendirse recibe `penalty {kind:"abandon"}` (si no, escaparía del -100).
- `close` en una sala del emparejador = esa copia se va (nadie es dueño de la sala).
- Informes: `live` / `match` con `mode:"ranked"` o `mode:"casual", casualKind:"quick"`; si el backend tiene las rutas
  del emparejador (contestó `mm/config`), `match` lleva además `sessionId` (= el `ref` de la sala, `cf-...`),
  `sessionAt` (creación de la sala), `fightIndex` (1..3), `teamOrigin` (por equipo 0 / 1: `"group"` o `"solo"`) y
  `players[].exit` (campos de B8). Con un backend viejo no se mandan (rechaza campos desconocidos).
- Al cerrarse, la sala le cuenta al Hub cómo terminó (`outcome`: si alguna pelea contó → historial; si hay que volver a la
  cola; a quién no; par incompatible).

### Grupos de 2 amigos (base de M-F)
- Diseño elegido: **cada miembro tiene su propio WebSocket del Hub** (cada uno con su token verificado, su ubicación, su
  "Match found" y su propio pase). El líder crea el grupo (`party {op:"create"}` → `party {code}`: 6 caracteres del
  alfabeto de los códigos) y el compañero entra con ese código (`party {op:"join", code}`). El líder busca; la búsqueda es
  de las 2 cuentas, los 2 reciben `queued` / `found` / `matched` y **los 2 tienen que aceptar**. Si uno se va del grupo, se
  cae o no acepta, la búsqueda del grupo termina (`dropped`).
- La invitación por apodo (W1b, sección 11) forma el mismo grupo (el que invita es el líder): nunca hace falta que un
  cliente presente el token de otro.

### Contrato con el backend (lo implementa B1; bto-back B8 eda40be / 51afbe6 ya trae config y penalty)
Todos con `X-TagTeam-Key`.
- `POST /tagteam/ingest/mm/profile {accounts:[accountId, ...]}` → `{accounts:[{accountId, ok, nick, points, rank,
  rankedPlayedSeason, banned, dev, cooldownUntil, recentOpponents:[{team, four, sessionId, at}], recentMates:[{partner,
  sessionId, at}]}]}`. Una cuenta con `ok:false` o baneada no busca ranked. 8 s de plazo.
- `GET /tagteam/ingest/mm/config` → `{matchmaking:{rankedEnabled, quickEnabled, windows:[{afterS, maxDiff}], acceptS,
  acceptMissLimit, acceptMissWindowS, acceptMissCooldownS, maxFightsPerMatch, suggestQuickS, maxGroupRankGap,
  historyLength, partnerHistoryLength}, ranks:{C,B,A,S,...}, ...}`. Caché 60 s; 404 o sin respuesta = los valores por
  defecto aprobados (y entonces la ingesta no lleva los campos de B8).
- `POST /tagteam/ingest/penalty {accountId, kind, matchRef, idemKey}`, `kind`: `selector_timeout`, `selector_back`,
  `abandon`, `accept_miss`. Idempotente por `idemKey` (`<ref>:<kind>:<cuenta>`; `mf-<key>:accept_miss:<cuenta>`). Desde la
  cola persistente (reintento en red / 5xx / 429 / 401, hasta 48 h).
- `POST /tagteam/ingest/match`: `sessionId`, `sessionAt`, `fightIndex`, `teamOrigin`, `players[].exit` (arriba); con
  eso el backend escribe los historiales (`recentOpponents` / `recentMates`) y las marcas de colusión.

### Límites nuevos
| qué | valor |
|---|---|
| conexiones al Hub por IP | 30 cada 10 min |
| mensaje al Hub | ≤ 4096 bytes; ≤ 20 cada 10 s (`partyLobby`: su propia ventana de 40 cada 10 s, limites13) |
| búsquedas | 6 por minuto por cuenta; 3 s después de `cancel`; una por cuenta |
| aceptar | 10 s; entrar a la sala: 45 s; selector sin pelea 1: 4 min |
| corte mientras busca | 20 s; ticket devuelto a la cola con el jugador ausente: espera 60 s su `hello` |
| par lento | 10 min sin volver a juntarse |

### Costo (plan gratis) — medido con `client/simmm.mjs` contra `wrangler dev --local` y `client/fakebackend.mjs`
- Mensajes **entrantes** por copia: Hub **3** (`hello`, `search`, `accept`), sala **5** (`hello`, `ready`, `links`,
  `result`, `leave`; el slot 0 +1 `fight`). Por partida de 4 con 1 pelea: **12 al Hub + 21 a la sala**. Cada revancha +5.
  Un rechazo de "Match found" +1 por copia que vuelve a aceptar.
- Pedidos a Durable Objects por partida (1:1): Hub ≈ 4 conexiones + 12 mensajes + 0-2 alarmas + 1 `outcome` ≈ **18**;
  `Gate` 8 (4 al Hub, 4 a la sala); sala ≈ 4 conexiones + 21 mensajes + 1 `mm-create` + ~3 alarmas ≈ **29**: **≈ 55 por
  partida** (más ~8 pedidos al Worker). Con 100.000 pedidos de DO por día gratis: **~1.800 partidas de 1 pelea por día**
  (~1.500 con 2 revanchas cada una), es decir ~5 búsquedas por minuto de promedio todo el día. Ahí deja de alcanzar: el
  paso siguiente es Workers Paid (5 USD/mes, ≈ 0,00001 USD por partida).
- Alarmas del Hub: **ninguna con reloj fijo**; un ticket ranked que espera solo despierta al Hub en cada escalón de la
  ventana y a los 300 s (≤ 6); quick, ninguna. Medido: 8 copias, 2 salas a la vez: 0-1 alarma en total.
- El Hub hiberna entre mensajes (estado en la clave `s`, ~1 fila escrita por mensaje que cambia algo). `ping` contestado
  por Cloudflare: [NV] si cuenta en la cuota (medir en M-G); el juego no necesita ping mientras busca (el Hub manda
  `queued` en cada escalón) salvo NAT muy agresivos: 1 cada 60 s de silencio como en la sala.
- Subpedidos al backend por copia: `verify-session` + `mm/profile` (+ `status` y `mm/config` en caché). Ranked vuelve a
  pedir el perfil si tiene más de 60 s.
- [NV] Cloudflare real: cuota real, hibernación real, CPU del planificador con muchos tickets (mira como mucho 16
  candidatos por ticket: ≤ 560 combinaciones por ancla).

### Cuántos buscan (parte buscando102; opcional, capacidad `"qc"` en el `hello` del Hub)
Pedido del dueño: en el menú online, junto a Partida rápida y Clasificatoria, **cuántos** jugadores están buscando (nunca
quiénes); en la pantalla de búsqueda, **cuatro casilleros** que se llenan a medida que aparece gente que podría jugar con
él (sin nombres, rangos ni equipos; no es un lugar reservado). Código: `src/hub.js` (`qSync` / `qPush` / `qCounts` /
`qFills`), `src/mm.js` (`couldMeet`, `fillOf`); pruebas `test/buscando102.test.mjs`.

- **Capacidad.** El juego que lo muestra manda `"caps":["mm","qc"]` en el `hello` del Hub. Solo a esa conexión: `welcome`
  lleva además `qc:true` y después llegan los dos mensajes de abajo. Sin `"qc"` (el juego 1.0.1 y anteriores) el Hub no
  manda **nada** nuevo: ni el campo `qc` ni mensajes. `"qc"` es del Hub solamente (las salas no lo miran).
- **`queueCounts {ranked, quick}`** (Hub → juego, en el menú: conectado, sin búsqueda propia y fuera de una partida):
  cuántas **cuentas** están buscando ahora (esperando o en un "Match found") en las colas que esa copia puede jugar
  (su `version`, `fp`, `dev` y `build`, las mismas claves que separan las colas; en quick juntas New mechanics on / off /
  any). Un grupo cuenta 2. Solo números: ningún apodo, id, rango ni puntos. (Parte int102: el juego lo muestra solo en
  las páginas donde se arma la búsqueda, Partida rápida y Búsqueda de Clasificatoria, no en la primera página del menú
  online; el Hub no cambia: esas páginas son "en el menú" para él.)
- **`searchFill {n, of:4}`** (Hub → juego, mientras su búsqueda espera en la cola; a los 2 de un grupo): cuántos de los
  4 casilleros se ven llenos: los suyos (1, o 2 en grupo) **más** las cuentas de los otros tickets de su misma cola que
  podrían jugar con él, **como mucho 3**. El 4 nunca llega por acá: con 4 posibles el planificador arma la partida y llega
  `found` como siempre; si el planificador no puede armarla (una condición que solo se ve con los 4), se queda en 3.
  "Podría jugar con él" = los filtros de los planificadores que se pueden decidir de a pares (`mm.js couldMeet`, condición
  necesaria): cuentas distintas y 4 como mucho; quick: New mechanics igual o alguno "any"; conexión elegida y latencia
  estimada (`connOk`) y pares incompatibles; ranked: los puntos de las 2 búsquedas dentro de **2 × la ventana** de la que
  permite menos (la regla de dispersión del planificador; "any" = sin límite) y, si las dos son grupos (solo pueden ser
  rivales como equipos formados), sus historiales (`canMatch`, `bothGroups`). Los historiales de un solo dependen de quién
  queda con quién en el 4: no se miran acá. Se miran como mucho `QC_LIMITS.SCAN` (64) búsquedas por búsqueda, las que más
  esperaron primero. La ventana se ensancha con el tiempo: los escalones ya despiertan al Hub (alarma existente) y ahí
  se recalcula.
- **Cuándo se mandan.** Después de cada evento que puede cambiarlos (`hello`, `search`, `cancel`, `accept`, `decline`,
  `party`, `status`, alarma del Hub, `outcome` de una sala), y **solo si el valor que esa conexión debe ver cambió**. Cada
  tipo como mucho **1 por segundo por conexión** (`QC_LIMITS.MIN_MS` = 1000): un cambio dentro de ese segundo sale cuando
  se cumple, con un único temporizador en memoria (nunca una alarma ni una escritura). Lo que la conexión no está
  mirando se olvida (en "Match found", en una partida, buscando no recibe `queueCounts`; en el menú no recibe
  `searchFill`) y al volver recibe el valor fresco. El último valor mandado vive en el adjunto de la conexión
  (`serializeAttachment`, 2-5 bytes por tipo), no en el almacenamiento.
- **Compatibilidad.**
  - Juego 1.0.1 + Worker nuevo: no manda `"qc"` → nada nuevo (probado en `test/buscando102.test.mjs`). Aunque le llegara
    un tipo desconocido, `port/src/gs/net_hub.c` lo pasa como evento `OTHER` que el menú ignora (solo mira `partyLobby` /
    `partyLobbySent`), y los campos desconocidos del `welcome` no se leen.
  - Juego nuevo + Worker viejo: el Worker viejo filtra las capacidades que no conoce (`parseCaps`, hasta 8: `["mm","qc"]`
    pasa) y no manda `welcome.qc`; el juego sin `qc` no dibuja casilleros ni números (nunca un 0 inventado).
- **Costo.** Pedidos: **0 nuevos** (el juego no manda nada nuevo; los mensajes salientes del Hub no se cobran como
  pedidos). Escrituras en el almacenamiento: **0** (el estado `s` no cambia; el último valor va en el adjunto). Alarmas:
  **0 nuevas**. Duración: el temporizador de 1 s solo existe cuando 2 cambios caen dentro del mismo segundo y mantiene
  despierto al Hub como mucho ese segundo (uno a la vez para todo el Hub); el resto se calcula dentro de eventos que ya
  despertaban al Hub. CPU por evento: O(conexiones + búsquedas × 64) comparaciones de pares, sin pedidos al backend.

## 11. Invitación a un grupo por apodo (parte W1b, M-F; opcional)

Decidido (ONLINE_DECISIONS l.201, 240, 262): Invite = escribir el NICK (único) de un jugador; si acepta se une al grupo de
quien invitó, que queda de **líder**; grupo de 2 (no se invita a más de 1); el rechazo **avisa** al que invitó; evitar el
spam (tras un rechazo, un tiempo sin poder volver a invitar + máximo por minuto: valores del agente); aviso abajo a la
izquierda en el juego (START acepta, CÍRCULO rechaza). Los amigos **no** son requisito: se puede invitar a cualquier cuenta
conectada que no haya bloqueado al que invita. Sin cuenta (guest): no invita.

### Presencia
Una invitación solo llega a una cuenta **conectada al Hub**: el juego mantiene abierto el WebSocket de `/v1/hub` (con su
`hello`) mientras está en el menú online, aunque no busque. Lo mismo que para buscar: una sola conexión por cuenta (la
nueva reemplaza a la vieja).

### Mensajes (todos en el WebSocket del Hub)
| dirección | `t` | campos | notas |
|---|---|---|---|
| A → Hub | `invite` | `nick` (1..32) | A no puede estar buscando ni en un grupo lleno; si tiene grupo, tiene que ser el líder |
| Hub → A | `inviteSent` | `id`, `nick` (lo que escribió), `expiresInS` (60) | **siempre igual**, exista o no el nick |
| Hub → B | `invited` | `id`, `from:{nick, letter}`, `expiresInS` | solo si B está conectado, no busca, no está en un grupo lleno y no bloqueó a A |
| B → Hub | `inviteReply` | `id`, `accept: true \| false` | |
| Hub → A | `inviteResult` | `id`, `result`: `accepted`, `declined`, `no_answer`, `cancelled` | `no_answer` a los 60 s cubre igual: nick que no existe, cuenta desconectada, que bloqueó a A, baneada, ocupada o que no contestó |
| Hub → B | `inviteExpired` | `id`, `why`: `timeout`, `cancelled` (A canceló, se fue del menú online o ya armó otro grupo), `unavailable` (al aceptar, A ya no podía) | |
| A → Hub | `inviteCancel` | `id` | |
| Hub → A y B | `party` | como en la sección 10 | al aceptar: el grupo de 2, A líder (el mismo mecanismo que el grupo por código) |

Errores (`error`, `fatal:false`): `bad_invite`, `invite_self` (su propio nick), `invite_needs_account`, `invite_rate`
(+`retryInMs`), `invite_pending` (ya invitó a ese nick y no venció), `party_full`, `not_leader`, `already_searching`,
`no_such_invite`.

Reglas:
- Vence a los **60 s**. Máximo **5 por minuto** y **3 abiertas a la vez** por cuenta; **una por nick** pendiente.
- Tras un **no**, el mismo A no le llega a B durante **5 min** (en silencio: A ve `no_answer`).
- **Cruzadas**: si B invita a A mientras la invitación de A a B está abierta, el grupo se forma en el acto (líder = el
  primero que invitó) y los dos reciben `inviteResult accepted`.
- Al formarse el grupo se cancelan las demás invitaciones abiertas de los dos.
- La regla de 2 rangos (P6) se controla al **buscar ranked** (`group_rank_gap`), no al invitar: el grupo puede jugar quick.
- Nunca se le dice a un cliente el `accountId` de otro, ni si un nick existe, ni si lo bloquearon.

### Lo que el Worker necesita del backend (B1)
```
POST /tagteam/ingest/friends/invite-check        (X-TagTeam-Key)
{ "fromAccountId": "<24 hex>", "nick": "<lo que escribió el jugador, 1..32>" }
-> 200 { "ok": true,  "accountId": "<24 hex>", "nick": "<nick real>", "friends": false, "blocked": false }
-> 200 { "ok": false }          // el nick no existe, la cuenta está baneada, o cualquier otro motivo para no invitar
```
- Búsqueda por **nick exacto** (sin distinguir mayúsculas, como el login de nicks).
- `blocked: true` si **cualquiera de los dos** bloqueó al otro (el Worker no entrega; el invitador ve `no_answer`).
- `friends`: informativo (hoy no cambia nada).
- No enumera: la respuesta va solo al Worker; el Worker contesta al cliente lo mismo en todos los casos.
- Sugerido: límite propio por `fromAccountId` (p. ej. 30 por minuto) por si alguien consiguiera la clave de ingesta.
- Sin la ruta (404): el Worker busca el nick solo entre las cuentas conectadas al Hub en ese momento (sin lista de
  bloqueos). Backend caído o 5xx: no se entrega nada (falla cerrado) y A ve `no_answer`.

### Costo de la presencia (plan gratis)
- Un jugador en el menú online sin buscar: **1 conexión** (1 pedido al Hub + 1 al `Gate`) + **1 mensaje** (`hello`) +
  2 subpedidos al backend (`verify-session`, `mm/profile`). Después, en reposo, **0 pedidos**: el Hub hiberna con los
  sockets abiertos (sin costo de duración).
- `ping`: lo contesta Cloudflare sin despertar al Hub. **[NV]** si cuenta como pedido en la cuota. Recomendación al juego:
  `ping` solo tras 60 s sin ningún mensaje (como en la sala). Peor caso si contara: 60 pedidos por hora por jugador
  conectado → 20 jugadores 3 h/día en el menú = 3.600/día (3,6 % de los 100.000 gratis). Si en M-G se ve que cuenta y hace
  falta, subir a 1 cada 5 min (12 por hora).
- Una invitación: +1 mensaje del que invita, +1 del invitado (`inviteReply`), +1 subpedido al backend (`invite-check`),
  0-1 alarma (el vencimiento; ninguna si contestan antes). Medido con `client/simmm.mjs --invite` (8 copias, 4 grupos
  por invitación, 2 salas ranked a la vez): **3,5 mensajes al Hub por copia** (antes 3) y la sala igual (5 por copia, +1 el
  slot 0).
- Un grupo deja de buscar en conjunto si uno se corta más de 20 s (la gracia de siempre).

## 12. Panel de admin de la cola (parte Q; solo lectura)

Para la pantalla "Cola" del panel de admin de BTLeague (fila EMPAREJADOR). **Solo la llama el backend**
(`GET /tagteam/admin/mm/queue`, `bto-back/TAGTEAM_API.md`); el navegador nunca habla con el Worker.

```
GET /v1/hub/admin/queue          X-TagTeam-Key: <TAGTEAM_INGEST_KEY>   (el mismo encabezado que ya usa el backend)
-> 200 foto (abajo)
 | 401 {"error":"unauthorized"}          sin clave o clave incorrecta
 | 403 {"error":"admin_not_configured"}  el Worker no tiene TAGTEAM_INGEST_KEY
 | 404                                   otro método
```
- La clave se compara en **tiempo constante** (SHA-256 de las dos y comparación de todos los bytes) y se recorta como en
  el backend. Ninguna variable `DEV_*` la abre ni la reemplaza. Sin secretos ni variables nuevas.
- **Solo lectura**: no saca cuentas, no cancela búsquedas, no cambia nada.
- Un rechazo (401 / 403 / 404) lo contesta el Worker sin despertar al Hub.

Respuesta (`cache-control: no-store`):
```
{ v:1, serverTime,
  config:  {rankedEnabled, quickEnabled, windows:[[seg, puntos|null], ...], acceptS, ranks:{C,B,A,S}, maxFights},
  totals:  {queues, entries, accounts, found, live, connected},          // SIEMPRE completos
  queues:  [{queue:"ranked|0.1.0|abababab|0", mode, version, fp (8 primeros hex de la huella), dev,
             entries, accounts, groups, nm:{on, off, any} | null (solo quick), longestWaitS, medianWaitS,
             window}],  // ranked: la ventana de la entrada que MENOS esperó (la que manda al armar); null = sin límite
  entries: [{queue, waitS, since, kind:"solo"|"group", members:[{nick, points, letter, guest}],
             rankPref (ranked; null en quick), conn:"best"|"good"|"any", nm, window (ranked: la de esa entrada)}],
             // mayor espera primero
  found:   [{mode, nm, acceptInS, accepted, of:4, diff, teams:[[{nick, points, letter, guest, accepted}, ...], [...]]}],
  live:    [{mode, nm, ageS, fightsDone, maxFights (ranked; null en quick), teams:[[{nick, points, letter, guest}, ...], [...]]}],
  truncated: {entries, found, live}, limits: {entries:200, found:50, live:100} }
```
- Colas: las mismas que nunca se mezclan (modo, versión, huella; dev aparte; ranked primero, dev al final). Una entrada
  con "Match found" ya no cuenta como buscando: está en `found`.
- **Tope de tamaño**: 200 entradas (las de mayor espera), 50 partidas esperando aceptar, 100 salas; los conteos de
  `totals` y `queues` son siempre completos y `truncated` dice cuántas quedaron afuera (250 entradas ≈ 60 KB).
- **Privacidad**: nick (≤ 32), puntos, letra, preferencias y espera. **Nunca**: id de cuenta, correo, IP, ubicación,
  token, id de ticket, `key` de "Match found", id / `ref` de sala ni pases. Invitado: `points` / `letter` en `null`.
- `fightsDone`: cada sala del emparejador le avisa al Hub al terminar cada pelea (`POST /progress {ref, fightsDone}`,
  pedido interno entre Durable Objects; nunca baja; si falla, el juego no se entera).

### Costo
- Cada consulta = **1 pedido al Worker + 1 pedido al Hub** (y, como mucho 1 vez por minuto, el `mm/config` del backend
  que el Hub ya cachea 60 s). El backend cachea la respuesta **5 s** y la web consulta solo con el botón "Actualizar" y,
  con la pestaña visible, **cada 30 s como máximo** (se frena con la pestaña oculta): un admin mirando el panel 1 hora =
  ≤ 120 consultas = ≤ 240 pedidos (0,24 % de los 100.000 diarios gratis). Varios admins dentro de los mismos 5 s = 1 sola.
- `progress`: **+1 pedido al Hub por pelea** en las salas del emparejador (+1 escritura de la clave `s`). Una partida de
  1 pelea pasa de ≈ 55 a ≈ 56 pedidos de Durable Objects (sección 10, "Costo").

## 13. Etiquetas de fin de partida: reglas en `start` y `tagsVersion` (parte C-T; opcional)

Especificación: `tagteam_pc_port/TAGS_RECON.md` (secciones 2 y 6, fila C-T) y `bto-back/TAGTEAM_API.md` sección 11.

### Lectura de la tabla
- `GET /tagteam/public/tags` del backend (ruta pública: **sin** `X-TagTeam-Key`), mismo origen que las demás rutas
  (`TAGTEAM_BACKEND_URL`: `https://` o `http://127.0.0.1` / `localhost`; otra cosa = no se pide nada).
- Caché de **60 s** por instancia. Plazo de 5 s por pedido. Un pedido fallido (red, 5xx, 404 de un backend sin la ruta,
  tabla inválida o demasiado grande) **no se repite durante 60 s**: como mucho 1 pedido por minuto por instancia, empiecen
  las sesiones que empiecen.
- Backend que no contesta: se usa la **última tabla buena** (no importa su edad). Sin ninguna: no hay reglas.
- Se pide en el `ready` de una sala todavía en `lobby` (fuera del candado de la sesión); la del `ready` que llena la sala
  queda **congelada para toda la sesión** (todas sus peleas), aunque el dueño guarde reglas nuevas en el medio.
- Las etiquetas **nunca** frenan ni rompen una sesión: cualquier problema = `start` sin `tags` e ingesta sin `tagsVersion`.

### `start.tags` (forma compacta)
Solo a las copias que declararon `"caps":["tags"]` en el `hello`. (Parte menus12, L: el juego lo declara en todos sus `hello` de sala, también en la del emparejador; guarda la tabla como texto, hasta 16 383 bytes, y la lee con `Bt3Tags_ParseWire` de `port/src/bt3_tags.c`, que la controla como `tagsWire`; si falta o no sirve usa la de su build. Una regla cuyo id el juego no conoce no tiene nombre ni frase en el juego: el menú de fin de pelea muestra el siguiente premio conocido del jugador, y si no hay ninguno, el id como nombre.)
Todas las copias con la capacidad reciben **los mismos bytes**.
```json
"tags":{"v":2,"b":180,"m":30,"f":60,"x":2,"t":[
  ["contra",190,2,1,"zc","","zc",">=",10],
  ["intocable",180,2,1,"hi","","hi","<=",5,"di_pm","<",100,"do",">=",3000],
  ["francotirador",40,1,1,"kb","kb","kb",">=",20,"near","<",350], ...]}
```
| compacto | backend (`/public/tags`) |
|---|---|
| `v` `b` `m` `f` `x` | `version` `baseSec` `minSec` `scaleFloorSec` `maxPerPlayer` |
| `t[i]` = `[id, rarity, need, scale, show, family, k1, op1, n1, k2, op2, n2, ...]` | una etiqueta, en el orden del backend |
| `scale` | `1` = true, `0` = false |
| `family` | `""` = sin familia (null) |
| condiciones | `all` aplanado de a 3: `[clave, ">=" \| "<=" \| "<", entero]`, de 1 a 4 |

No se pierde nada: de la forma compacta se reconstruye la tabla del backend (lo comprueba `test/tags.test.mjs`). El juego
(G-T2) la lee con el mismo algoritmo que `bt3_tags.c` usa con la tabla del build.

### Por qué compacta: el tope de tokens del juego (medido)
El lector JSON del juego (`port/src/gs/net_relay4.c`, `JTOKS = 768`) tiene 768 tokens para **todo** un mensaje (cada valor
y cada clave = 1). Si un mensaje no entra, el juego no lo entiende entero (un `start` perdido = la sesión no arranca).
Medido con `test/tags.test.mjs` (tabla v2, 19 etiquetas):

| | tokens | bytes |
|---|---|---|
| `tags` en la forma del backend | 399 | 2130 |
| `tags` compacto | **222** | **934** |
| `start` sin reglas, 8 candidatos por par y `cfg` del host | 210 | 1454 |
| el mismo `start` con `tags` compacto | **432** | 2389 |
| el mismo `start` con la forma del backend | 609 | — |
| `start` de una sala del emparejador (3 candidatos por par, bloque `mm`), sin reglas | 154 | 1056 |

(Parte menus12, L: desde la parte T4 el lector del juego tiene `JTOKS = 4096` y 64 KB por mensaje. El presupuesto subió a **800 tokens y 12 288 bytes**: entra la tabla más grande que admite el panel, 40 etiquetas de 4 condiciones con nombres de 24 letras = 773 tokens / 10 655 bytes; un `start` entero con ella y 8 candidatos por par = 978 tokens / 12 111 bytes, medido en `test/tags.test.mjs`. Lo que sigue es la medición de antes.) Presupuesto anterior del Worker para `tags`: **320 tokens y 2048 bytes** (`TAGS_WIRE_MAX_TOKENS` / `TAGS_WIRE_MAX_BYTES` en
`src/backend.js`). La v2 usa 222. Una tabla más grande (el panel admite hasta 40 etiquetas con 4 condiciones) se trata como
"sin tabla": `start` sin `tags`, ingesta sin `tagsVersion`, el juego usa la de su build y el backend la vigente. Con la
forma compacta, cada etiqueta cuesta 7 tokens + 3 por condición: sobre la v2 entran unas 9 etiquetas más de una
condición. Si algún día hace falta más, el juego puede subir su `JTOKS` (y este presupuesto con él).

### `tagsVersion` en `/ingest/match`
- Campo de primer nivel del cuerpo (fuera de `summary`, no le suma claves): la `v` de la tabla congelada de la sesión.
- Solo si la sesión tiene tabla, o sea si el backend contestó `/public/tags`, **y** (parte menus12, L) todas las copias de los luchadores de la pelea declararon `caps` `tags`: una copia sin la capacidad mostró los premios de la tabla de su build, y la versión congelada registraría premios que nadie vio. Sin `tagsVersion` el backend usa sus reglas vigentes. Un backend sin esa ruta tampoco conoce el
  campo (rechazaría el cuerpo con 400 y el informe se descartaría); por eso **el backend con C-T (bto-back, DTO con
  `tagsVersion`) se despliega antes o junto con este Worker**.
- Va en el informe encolado (sección 6): un reintento manda los mismos bytes (la ingesta es idempotente por `matchId`).

## 14. Lobby por código con CPUs / lugares vacíos, reglas de la sala y grupo (parte lobbyfull; opcional)

Nada cambia para un juego sin esta parte: sin `free` en la `cfg` del slot 0, la sala sigue siendo de 4 jugadores.

- **`cfg.free`** (en el `ready` del slot 0, la `cfg` que el servidor reparte tal cual en `start`): 4 letras, una por slot
  del punto de encuentro: `H` un jugador, `C` una CPU, `E` vacío; con `cfg.teams` (4 letras `A` / `B`). Vale solo con el
  slot 0 `H`, 2 jugadores como mínimo, cada equipo con 1 o 2 luchadores (`H` y `C` cuentan, `E` no) y algún lugar que no
  sea `H` (`lobbyPlan` en `src/match.js`); si no, la sala es la de 4 de siempre.
- La sesión **arranca** cuando los slots `H` tienen su jugador, conectado y en `ready`, y no hay nadie en un slot que no sea
  `H`. Solo esos slots reciben `start`; `peers`, enlaces (`links`, `route`, `punch`) y `PAIRS` son solo entre ellos.
- Si el host ya mandó su `ready` con `free` y los lugares cambian (alguien entra a un lugar libre o un jugador se va), el
  servidor le saca el `ready` y le manda **`{"t":"unready","why":"places"}`**: el host puede volver a empezar. Mientras el host
  está empezando, un `hello` nuevo recibe `error started`.
- `fight` / `result`: `players` = exactamente los jugadores de la sesión (2 o 3 entradas; las CPUs no van). La sala de 4
  sigue exigiendo 4 entradas, 2 por equipo.
- **Informes**: una sesión con lugares libres NO manda `/ingest/match`, `live` ni `link-quality` al backend (la sala no da
  puntos y el contrato pide 4 cuentas); el abandono (`report` de `leave`) sí. Los cosméticos de esa sesión no se piden
  (cuentas `null`): trajes base.
- **`room`** (juego → servidor, solo el slot 0, solo en `lobby`, objeto de hasta 512 bytes): lo que el host muestra a los
  demás mientras esperan (el juego usa `{"r":"<reglas hex>","f":"<4: - jugador, C, E>","t":"<4 equipos o ?>","lv":<0..4>}`).
  El servidor lo guarda y lo reenvía a los demás (`{"t":"room","room":{...}}`) y va en el `welcome` de quien entra después.
  No es la configuración real: la real es la `cfg` del `ready` del host. El juego manda uno por cambio, con 1,5 s entre dos.
- **Hub, `partyLobby {code}`**: un miembro de un grupo de 2 manda el código de su sala; su compañero recibe
  `{"t":"partyLobby","code","from"}` (el juego muestra el aviso de abajo a la izquierda: START entra con ese código); quien
  lo mandó recibe `partyLobbySent`. Errores: `no_party`, `bad_code`, `party_lobby_wait` + `retryInMs` (limites13, dueño 2026-12-02: los mismos topes que a un amigo, ver sección de amigos: 10 por segundo y 100 por hora por cuenta, 5 s al compañero).
- Costo: `room` = 1 mensaje por cambio del host; `unready` / `partyLobby` = 1 cada uno. Ningún pedido al backend nuevo.

### (parte randsel) Volver a la sala después de la pelea (sala por código)
- `leave {frame, why: 6}`: la sesión de una sala por código terminó **de vuelta a la sala** (el menú final "Back to the Lobby",
  el líder que vuelve atrás desde el selector, alguien que se fue de la pelea, el menú de pausa "Everybody Back to the
  Lobby"). La primera hace `relobby`: la sala vuelve a fase `lobby` con el MISMO código, jugadores, `cfg` del líder y mensaje
  `room`; quien ya se había ido (`leave` sin why 6, "Back to Online Menu", o se cayó) queda afuera; a todos se les manda
  `relobby {by, players}`. Cada copia vuelve a entrar con el mismo código (hello de reconexión por cuenta: mismo lugar) y
  tiene `RELOBBY_MS` (60 s) para hacerlo; si no, su lugar se libera (si es el líder, la sala se cierra `host_left`). El líder
  también manda `leave why 6` (no `close`). Probado: `test/lobbyfull.test.mjs` "back to the lobby".

## 15. Amigos: presencia, aviso en vivo y Lobby a un amigo (parte friends; opcional)

La lista de amigos, las solicitudes y los topes son del **backend** (rutas `/tagteam/me/friends*` de TAGTEAM_API.md §9.5,
con el token del jugador): el Hub no guarda amistades. Solo comparte la **presencia** entre amigos y avisa en vivo.

### Presencia
- Estado de una cuenta para sus amigos: `off` (no está conectada al Hub = no está en Dragon Online), `on` (en el menú
  online), `match` (en una partida: el juego lo dice con `status`, o una partida que armó el Hub).
- En el `hello` (cuenta, no invitado) el Hub pide **una vez** `POST /tagteam/ingest/friends/of {accountId}` →
  `{ok, friends:[accountId]}` y lo guarda mientras la cuenta está conectada (se borra 20 s después de irse). Sin la ruta
  (backend viejo, 404) o sin backend: nadie (`known:false`). La presencia solo viaja entre esas cuentas.
- Después del `welcome`: `{t:"friends", known, list:[{nick, s:"on"|"match"}]}` (solo los conectados) y a cada amigo
  conectado `{t:"friendStatus", nick, s}`. Al irse: `friendStatus ... s:"off"`.

### Juego → Hub
- `{t:"status", s:"menu"|"match"}`: al empezar / terminar la sesión de 4 (Quick, Ranked o Lobby). Igual al anterior =
  nada. Otro valor: `error bad_status` (no fatal).
- `{t:"friends"}`: la foto de los amigos conectados otra vez (`friends`). Sin pedido al backend.
- `{t:"friendPing", nick}`: después de hacer con ese apodo algo de amistad en el backend (pedir, aceptar, rechazar,
  cancelar, eliminar). El Hub pregunta `POST /tagteam/ingest/friends/relation {accountId, nick}` →
  `{ok:false}` | `{ok:true, accountId, nick, friends, pendingToThem, pendingToMe}`, corrige sus listas de presencia y, si
  esa cuenta está conectada, le manda `{t:"friendsDirty"}` (= "mirá tu lista de nuevo": el juego vuelve a pedir
  `GET /me/friends`). Si quedaron amigos, cada uno recibe enseguida el `friendStatus` del otro. **A quien manda no se le
  contesta nada** (no enumera cuentas). 10 por minuto por cuenta (`friend_ping_rate` + `retryInMs`); apodo malo:
  `bad_nick`; invitado: `friends_need_account`. Backend sin la ruta: solo se avisa a un apodo conectado ahora.
- `{t:"partyLobby", code, nick}` (con `nick`): el código de MI lobby a un **amigo conectado** (lista de `friends/of`).
  Le llega `{t:"partyLobby", code, from, friend:true}` (una oferta: entrar es su propio Join con ese código) y a mí
  `{t:"partyLobbySent", code, nick}`. No es amigo o no está conectado: `not_friend_online`. Topes (limites13, dueño 2026-12-02; antes 10 s por cuenta y 10 s por amigo): 10 por segundo y
  100 por hora por cuenta (sumando amigos y compañero) y 5 s al mismo amigo (`party_lobby_wait` + `retryInMs`; el de la hora lleva además `hour:true`). Lo que pasa el tope se rechaza sin desconectar: los `partyLobby` cuentan en su propia ventana de 40 mensajes cada 10 s, no en la de 20 de los demás mensajes. Sin `nick` sigue igual que en la sección 14.

### Costo (plan gratis)
Un pedido al backend por `hello` (subpedido del Durable Object) y uno por `friendPing` (solo tras una acción del jugador);
nada con reloj; los `friendStatus` son mensajes del WebSocket ya abierto (uno por amigo conectado y por cambio).

## 16. Expulsar / banear, el líder en cualquier lugar y el reparto a los espectadores (parte espect12; opcional)

Nada cambia para un juego sin esta parte (sin `kick`, `tolobby`, `watch`, `feed`, `pc`).

### Identidad de la PC (contrato `pc`, REGLAS_AGENTES_INTEG12.md)
- `hello` (Match y Hub) puede llevar `"pc":"<32 hex>"`: un id al azar de la copia (`<BT3_SAVES o saves>/tagteam_pc.txt`).
  Mal formado: se ignora. Se guarda SOLO en el attachment (`pcId`); nunca va a otro jugador, a un log ni al backend.

### El líder se sienta en cualquier lugar
- `s.lead` = el lugar del líder (0 al crear). `seat {from, to}` acepta 0..7 y puede mover al propio líder (a un lugar libre
  o intercambiando, también con la sala llena 4 + 4); el líder sigue al moverse. `welcome.lead` y la entrada del roster
  `lead:true` dicen dónde está. Todo lo "solo el host" (`room`, `seat`, `cfg` del `ready`, `close`, `kick`, `tolobby`) es
  del lugar del líder, no del 0. Con el líder en un lugar de espectador (4..7) él puede mandar esos mensajes; los demás
  espectadores siguen sin poder (`spectator_readonly`).
- Con el líder mirando: el lugar 0 es un lugar más (H / C / E en `cfg.free`, `lobbyPlan(cfg, true)`); la sesión arranca
  solo con el `ready` del líder (y los jugadores listos). `cfg.lobby.ld` = el lugar del líder (las copias saben si juega).

### `kick {slot, ban}` (juego → servidor, solo el líder, sala por código, en la sala o con la pelea en curso)
- Al echado: `{"t":"kicked","ban":bool}` y se cierra su socket (4002). Al líder: `kickDone`.
- Expulsado: puede volver a entrar con el código. Baneado: su cuenta, su `pc` y su conexión (`CF-Connecting-IP`), como
  SHA-256 con una sal de la sala, se rechazan en el `hello` (`error banned_room`) mientras exista la sala (hasta 32).
  `DEV_BAN_IP_OFF=1` deja afuera la conexión SOLO con un backend local o sin backend (pruebas: todos en 127.0.0.1).
- Un jugador de la pelea en curso: la pelea se corta, todos a la sala (`relobby` con `why:"kick"`; las copias que
  siguen en la sesión la dejan al oírlo). Un espectador: la pelea sigue. Errores no fatales: `kick_host_only`, `bad_kick`.

### `tolobby` (el líder que mira: "Todos a la sala")
- Con la pelea en curso: `relobby` con `why:"leader"`; las copias de la sesión vuelven a la sala. Otro: `tolobby_host_only`.

### El reparto a los espectadores (opción A del dueño)
- Al empezar la sesión de una sala por código, el lugar más bajo que juega recibe en `start` `"feed":{"next":0}`: esa copia
  (la emisora) manda, 2 veces por segundo (mensajes de hasta 240 cuadros mientras se pone al día), las entradas CONFIRMADAS de los 4 mandos: `{"t":"feed","b":<primer cuadro>,
  "n":<cuadros>,"d":"<base64>"}` (formato en `port/src/gs/net.c` `mesh_feed`). Nunca espera respuesta; si no puede
  encolar, descarta y deja de mandar en esa sesión.
- El servidor acepta solo: sala por código, sesión en curso, la emisora nombrada, cuadros contiguos, `d` base64 de hasta
  6000 caracteres y hasta 240 cuadros, hasta 40 por 10 s (más: `feedOff {why:"rate"}`; más de 120: se cierra el socket), hasta 32 M de
  caracteres por sesión (`feedOff {why:"total"}`); un hueco = `feedOff {why:"gap"}`. Matchmaker: nunca. `SPECTATE_OFF=1`:
  nunca.
- Lo reparte (mensajes salientes, sin costo) a los sockets que miran: los que esperan en la sala al empezar
  (`feedStart {sessionId, cfg, humans, emitter, nicks, next}` y después cada `feed`), y los que piden `watch` (un
  espectador / el líder que mira; el que llega tarde recibe `feedStart` + `feedBulk {items}` con toda la historia, uno cada
  10 s por socket). `unwatch` deja de recibir. Un jugador que pide `watch`: `feedNone`.
- Historia: en memoria y cada 16 mensajes una fila `fd:<n>` (~8 s); se borra entera al terminar la sesión (vuelta a la
  sala o cierre: `feedEnd` a los que miran).

### El espectador en el juego (parte espect12b)
- `c` de cada mensaje del feed (base64, ≤ 116 caracteres; el Worker lo guarda y lo reparte tal cual): byte 0 = 1, byte 1 =
  bit 0 la configuración de la sesión (solo en el mensaje del cuadro 0: lo que las copias toman de los saludos de la malla:
  retardo, reglas y palabra de sesión del lugar 0 del juego, cámara/temblor de cada lugar, tipo de cada lugar H/C/E, nivel de
  CPU, anfitrión y líder, el lugar del juego de la emisora, el lugar del Worker de cada luchador, la versión y la huella de
  datos; 72 bytes), bit 1 el último valor de control seguro de la emisora (cuadro, valor: 12 bytes). Formato en
  `port/src/gs/net.c` `mesh_feed_c`.
- `feedBulk`: mensajes de hasta 48.000 caracteres (el juego lee hasta 64 KB por mensaje).
- Cosméticos: los que miran reciben los `cosmetics` de los 4 lugares que juegan (ninguno `self`), cuando se mandan a
  las copias; el último juego queda en memoria (nunca en storage) y va a quien empieza a mirar después de su historia; se
  olvida al terminar la sesión.
- El espectador solo manda `watch` / `unwatch` (elecciones suyas, sin temporizador) y, si es el líder, `tolobby` o
  `close` como antes.

### Costo (tarifa oficial vigente al 2026-11-29; cálculo en PARTE_espect12.md)
- Por hora de pelea: 7.200 mensajes entrantes = 360 pedidos (20:1), ~450 filas escritas, duración ~0,9 GB-s (peor caso sin
  hibernar: 460,8 GB-s). Igual con 1 o 4 espectadores (lo saliente no se cobra).

## 17. El compañero de grupo en el menú: su aspecto y sus cosméticos guardados (parte menus12, B; Hub)

El menú online muestra el modelo del compañero de grupo (sección 10, grupos de 2) como él lo tiene guardado: personaje
favorito, traje, versión dañada, skin y accesorios.

- **`look` (juego → Hub)**: `{"t":"look","c":<-1..160>,"cos":<0..3>,"dmg":<bool>}`: el favorito guardado de ESTE jugador
  (`c` -1 = ninguno; sin favorito, `cos` 0 y `dmg` false). El juego lo manda una vez por conexión (después del `welcome`) y
  cada vez que cambia. Valores fuera de rango: `error` `bad_look`. Igual al anterior: no hace nada. El Hub lo guarda con la
  conexión (el adjunto del WebSocket: sobrevive a la hibernación del objeto) y una copia en memoria; nunca en el storage
  ni en el backend.
- **`groupCosmetics` (Hub → juego)**: a cada miembro de un grupo de 2, sobre su compañero, cuando el grupo se forma, cuando
  uno de los dos vuelve a conectarse y cuando cambia un `look`:
  `{"t":"groupCosmetics","n":0,"slot":4,"state":"ok"|"none","character":<c>|null,"expiresAt":...,"chars":{...},"items":{...},"look":{"c","cos","dmg"}|null}`
  = el mismo manifiesto que `cosmetics` (sección 4: `chars`, `items` con sus URL de 10 min, claves, iv y hashes; `chunk` /
  `chunks` si no entra en uno; `why` con `state:"none"`), sacado de `POST /tagteam/ingest/cosmetics/session` (la ruta de
  siempre, `X-TagTeam-Key`) con `characters` = el favorito de cada uno (solo ese personaje). `look` null = el compañero
  todavía no dijo el suyo (el juego usa su perfil público). Un invitado no tiene cosméticos (no se pide nada para él).
- **Topes**: un pedido al backend por grupo cada 5 s como mucho (los cambios en el medio esperan y sale uno, con el último
  `look`), 30 por hora por grupo (`why:"rate"`); un pedido que falla espera 5 s, 10 s, 20 s ... hasta 5 min (`why:
  "unavailable"`; el juego conserva lo que el compañero llevaba). Cada mensaje <= 12 KB (`GC_LIMITS`, `src/hub.js`: el
  lector del Hub en el juego toma 16 KB; el juego lee `groupCosmetics` con el lector del gestor de cosméticos).
- Nada nuevo en el backend. Pruebas: `test/group_cosmetics.test.mjs`.

## 18. Invitados sin cuenta en la Lobby y la partida rápida (parte menus12; numerada 18 en la integración 12, la 16 es la de espect12)

- Decisión del dueño (2026-11-29): sin cuenta se puede jugar SOLO Lobby y partida rápida; nada de cuenta (ranked, amigos, invitaciones, tienda, perfil, puntos, Zeni).
- `hello` con `"token":"guest"` (Hub y sala). El Worker lo acepta con un backend real si `GUESTS` no es `"0"` (por defecto `"1"` en wrangler.toml; `"0"` = `guests_disabled` al instante). Sin backend solo con `DEV_ALLOW_GUESTS=1` (pruebas, como antes).
- Identidad: del `pc` del contrato (32 hex, si viene bien formado): SHA-256 de `tt-guest|<pc>` da su id del Hub (`g` + 22 hex + `0`) y su `guest-<1000..9999>`: la misma PC es el mismo invitado; el `pc` no sale del objeto. Sin `pc` válido: uno al azar.
- Tope por IP: cada `hello` de invitado (Hub o sala) cuenta en `GATE_LIMITS.guest` (20 por hora por IP; `too_many_guests`, permanente para esa conexión). Las cuentas no cuentan en ese tope.
- En el Hub: misma cola de partida rápida que las cuentas (no es la cola de desarrollo); `ranked_needs_account`, `friends_need_account`, `invite_needs_account` como antes.
- Informes: una pelea con algún invitado NO se informa al backend (`/ingest/match` pide cuentas; ni puntos ni estadísticas casual para nadie de esa pelea), igual que las sesiones de invitados de antes.
- Cosméticos: un solo pedido con las cuentas presentes (1..4); el lugar de un invitado, de una CPU o vacío recibe `none` (traje base) en todas las copias; un invitado recibe los cosméticos de las cuentas como cualquier rival (lo entregado para esa pelea), nada de cuenta. Sin ninguna cuenta: ningún pedido ni mensaje.

## 19. Reportar a un jugador (parte reportes13; opcional)

Decisión del dueño (ONLINE_DECISIONS): los jugadores pueden reportar a otros (chat / conducta); los reportes se ven en el
panel de BTLeague (`/tagteam/admin/reports`, ya existente) y los que tienen muchos salen destacados. El `leave` lo sigue
mandando el Worker solo (sección 6). Nada cambia para un juego sin esta parte; un Worker sin ella contesta
`error unknown_type` (no fatal en el juego).

### `report {slot, why}` (juego → servidor, sala: Match)
- `slot` = el LUGAR de la sesión del reportado (0..7; el juego lo saca de `start.peers`), nunca un id de cuenta; `why` =
  `toxic` | `cheat` | `other` (exacto). Sin texto libre: el juego no manda nada escrito.
- Lo puede mandar cualquier jugador de la sesión (lugares 0..3, y el líder aunque mire); un espectador común recibe
  `spectator_readonly` como con todo lo demás.
- El servidor comprueba, con lo que él mismo sabe de la sesión: el que reporta tiene cuenta (no invitado); en ese lugar hay
  alguien de ESTA sesión (puede haberse ido en la pelea), con cuenta y que no es el mismo. Así solo se puede reportar a
  quien compartió esa sala / pelea.

### `reportAck {slot, ok, code?}` (servidor → juego, solo al que reportó; no se cobra)
- `ok:true` = aceptado y encolado para el backend. `ok:false` con `code`: `dup` (ya lo reportó en esta pelea),
  `limit` (tope), `no_account` (él o el reportado sin cuenta), `self`, `not_here` (nadie en ese lugar), `unavailable`
  (Worker sin backend), `bad_report` (mensaje mal formado). Nunca cierra la conexión.

### Topes (anti-abuso y costo; `LIMITS` en `src/match.js`)
| qué | valor |
|---|---|
| por reportante y reportado | 1 por pelea (la sala antes de la primera pelea cuenta como pelea 0); otra categoría no lo hace nuevo |
| por reportante | 3 por hora móvil (`REPORT_PER_HOUR`, `REPORT_WINDOW_MS`) y 8 por sesión (`REPORT_PER_SESSION`; una sesión dura 4 h como mucho) |
| el exceso | se descarta: solo `reportAck` con `limit` (saliente, no se cobra), nada al backend |
| mensaje | el tope general (≤ 8192 bytes, 20 mensajes / 10 s por conexión, sección 7); el juego manda ~40 bytes |
| al backend | por la cola de la sesión (sección 6): reintentos 5, 10, 20 s... hasta 10 min, 48 h, idempotente (`dedupeKey`) |

Los topes por hora y por sesión son de la sesión (el Durable Object de la sala); un mismo jugador en otra sala empieza de
nuevo, pero solo puede reportar a quienes estén con él en esa sala. Un tope global por cuenta (entre salas) iría en el
backend (no está; ver PARTE_reportes13.md).

### Lo que llega al backend (`POST /tagteam/ingest/report`, `X-TagTeam-Key`)
`{source:"player", reporterId, targetId, matchId?, reason, text, dedupeKey}`:
- `reporterId` / `targetId` = las cuentas (24 hex) que el Worker tiene de cada lugar; `matchId` = `<sessionId>-<n>` de la
  pelea (sin pelea todavía: no va); `reason` = `why`; `text` = contexto escrito por el Worker (`"ranked, fight 2"`,
  `"quick, fight 1"`, `"lobby, room"`), nunca texto del cliente; `dedupeKey` = `<matchId>:p:<reporter>:<target>`.
- NO va: IP, `pc`, nick, ni nada que mandó el cliente fuera de `slot` / `why`. La hora la pone el backend (`createdAt`).
- A diferencia de `/ingest/match`, también sale en una sesión con invitados (el reporte es entre dos cuentas).

| id | ruta | cuándo | cuerpo |
|---|---|---|---|
| `rep:<matchId>:p:<reporter>:<target>` | `/tagteam/ingest/report` | `report` aceptado | `{source:"player", reporterId, targetId, matchId?, reason, text, dedupeKey}` |

Pruebas: `test/reports.test.mjs`.


## 20. Chat entre jugadores (parte chat13; opcional)

Decisiones del dueño (TAREA_chat13.md, 2026-12-02): chat en la sala de la Lobby, el selector, la votación de mapa, la pelea y
la pantalla del final (todo eso es la sesión de esta sala: `Match`), no en el menú principal ni en la búsqueda (Hub). Canales
"Todos" y "Compañero". 100 caracteres, 1 línea por segundo y como mucho 5 cada 10 s; todo pasa por el Worker; lo que sobra se
descarta con un aviso de "esperá" y **nunca desconecta a nadie**. Solo las palabras **graves** del filtro de nicks se tapan con
`***`. Nada del chat se guarda, salvo las últimas líneas de cada cuenta para adjuntarlas a un reporte de ella (se borran con
la sesión). Un Worker sin esta parte contesta `error unknown_type` (el juego lo ignora).

### `chat {ch, text}` (juego → servidor, sala: Match)
```json
{"t":"chat","ch":"all","text":"hola"}
```
- `ch` = `all` | `team`; `text` = hasta **100 caracteres** (no bytes). El servidor saca caracteres de control, de dirección
  (U+202A..U+202E, U+2066..U+2069) y de ancho cero, junta los espacios y recorta las puntas; vacío o más largo = `bad_chat`.
- **Quién escribe**: los jugadores de los lugares 0..3 (los invitados de una sala por código también). **Solo leen**: los
  espectadores (lugares 4..7), el líder mientras mira (en un lugar de espectador, o el lugar 0 con `W`) y un invitado de una
  sala del emparejador (partida rápida). Lo que manden recibe `chatNo readonly`.
- **A quién llega**: `all` = a todos los de la sesión (espectadores incluidos); `team` = a los jugadores del equipo de quien
  escribe (nunca a espectadores). El equipo: el del servidor en una sala del emparejador; en una sala por código, el de la
  pelea en curso (o la última de la sesión), si no la `cfg.teams` del líder, si no la `t` de su mensaje `room`. Sin equipo
  conocido: `chatNo no_team`.
- Este mensaje **no cuenta** en el tope general de la sección 7 (20 cada 10 s, que cierra la conexión): tiene sus propios topes.

### `chat {from, nick, ch, text}` (servidor → juego; saliente, no se cobra)
- A cada destinatario, **también a quien lo escribió** (es su confirmación: el juego muestra su propia línea cuando vuelve).
- `from` = el lugar (0..3) de quien escribe; `nick` = su nick (el de la cuenta o `guest-<n>`); `text` = la línea limpia, con
  cada palabra grave como `***`.

### `chatNo {code, retryInMs?}` (servidor → juego, solo a quien escribió; no se cobra)
`wait` (tope; `retryInMs` = cuánto falta para que entre la próxima), `readonly`, `no_team`, `bad_chat`. Nunca cierra la conexión.

### Topes (`CHAT_LIMITS` en `src/chat.js`)
| qué | valor |
|---|---|
| línea | 100 caracteres; mensaje entero ≤ 1024 bytes |
| ritmo por lugar | 1 por segundo y 5 cada 10 s (la cuenta vive en el attachment del socket: sin escrituras) |
| el exceso | `chatNo wait` (saliente) y no se reparte; la conexión sigue |
| inundación (solo un cliente modificado: el juego manda 1 por segundo como mucho) | pasados 30 mensajes de chat en 10 s de un socket, ni siquiera se contesta; la conexión sigue |

### El filtro de palabras graves
- La lista: `GET /tagteam/ingest/chat-filter` (`X-TagTeam-Key`) del backend → `{severe:[...]}` = las palabras `severe` vigentes
  del filtro de nicks (las por defecto más los cambios del dueño en el panel; TAGTEAM_API.md sección 10b). Caché por isolate
  de 10 min; si el backend no contesta se usa la última copia buena (hasta 24 h) y se vuelve a pedir recién a los 60 s
  (nunca un pedido por línea). Sin lista (backend viejo sin la ruta, o caído desde el principio): las líneas pasan sin tapar.
- La comparación es la del filtro de nicks (sin tildes, minúsculas, números y símbolos de disfraz a letras, letras repetidas)
  pero **palabra por palabra** de la línea: una palabra grave tapa la palabra que la contiene (`***`), nunca un par de palabras
  (para no tapar frases inocentes que la formen entre dos). Además, una tira de 3 o más palabras de una sola letra
  (`n i g ...`) se lee junta y se tapa solo el pedazo que la forma. Las groserías comunes (lista `moderate`) pasan.

### Líneas en el reporte (sección 19)
- El servidor guarda, por cuenta (no invitados), sus **últimas 10 líneas** tal como las escribió (`chat:<cuenta>` en el
  almacenamiento del Durable Object: una escritura por línea aceptada); se borran al cerrarse la sesión.
- Un `report` aceptado lleva `chat: [{at, ch, text}]` = las **últimas 5** líneas del reportado que el que reporta pudo leer
  (`all`, y `team` si es de su equipo), de los últimos 30 min, tal como se escribieron (el moderador ve lo que se dijo, no lo
  tapado). Sin líneas: sin el campo. Nada del chat del cliente que reporta: es lo que vio el Worker.

### Costo
- Cada línea = 1 mensaje entrante (se cobra a razón de 20 por pedido); los repartos son salientes (gratis). Peor caso aprobado:
  4 jugadores escribiendo al tope (5 cada 10 s) una pelea de 30 min = 3600 mensajes = 180 pedidos.
- El tiempo activo del Durable Object: medido en local (ver `decomp/tagteam_pc_port/PARTE_chat13.md`).

Pruebas: `test/chat.test.mjs`.

## 21. Racha de victorias y "solo el mismo build juega junto" (parte rachajuego13; numerada 21 en la integración 13, la 20 es el chat de chat13)

### `game.build` (Hub y Match)
- El `hello` (Hub y sala) puede traer `game.build`: el commit de git del que salió el ejecutable (7..40 hex, minúsculas; el
  juego lo graba al compilar: `BT3_COMMIT` → `PORT_COMMIT`, `gs/net_update.c Port_BuildCommit`). Es el mismo en Windows,
  Linux y Mac. Opcional: un juego viejo no lo manda y vale `""`; todos los `""` son el mismo build (como antes).
- **Sala por código**: además de `version` y `fp`, el `build` tiene que ser el del creador: si no, `error`
  `build_mismatch` (y se cierra, como `version_mismatch`). Un juego sin `build` contra un creador con `build` también es
  `build_mismatch` (en la práctica ya difiere la versión: `version_mismatch` va antes).
- **Emparejador**: la cola es `modo | versión | huella | dev | build`: builds distintos nunca se juntan. Un grupo necesita
  el mismo build (si no, `party_version`). La sala del emparejador guarda el build de la cola y rechaza otro
  (`build_mismatch`, el pase no se gasta). El listado de colas del panel (admin) sigue agrupando sin el build.
- `version_too_old` sigue saliendo del mínimo del panel (`minGameVersion` contra `game.version` = `<R/10000>.<R/100%100>.<R%100>`,
  `PORT_RELEASE`); el juego lo dice con "Tu versión está desactualizada".

### La racha (TAGTEAM_API.md sección 12)
- Hub `welcome`: `me.winStreak` y `me.winStreakMult` (del `mm/profile` que el Hub ya lee en el `hello`; sin campos si el
  backend no los da) y `cfg.winStreak: {on, steps: [[from, mult en centésimos], ...]}` (de `GET /ingest/mm/config`, que el
  Hub ya lee; ausente si el backend no tiene la tabla). Ningún pedido nuevo al backend.
- El Hub pasa a la sala del emparejador la racha de cada lugar (`slots[].streak {n, m}`, del perfil de la búsqueda). En una
  sala por código sale de la MISMA lectura de `mm/profile` por cuenta que ya se hacía para la letra de rango.
- Una copia que declara `caps:["streak"]` recibe en `start` (y `session`) `streak: [[winStreak, mult en centésimos] | null, x4]`
  por lugar de la sala 0..3 (100 = sin fuego; `null` = sin cuenta / no se sabe). Una copia sin el cap no recibe nada.
- Revanchas: cuando `POST /ingest/match` responde con `players[].winStreakAfter` / `winStreakMult`, la sala actualiza y
  manda una vez `{"t":"streak","n":<pelea>,"streak":[...]}` a las copias con el cap que siguen ahí. Regla del
  multiplicador mostrado: `after = 0` → 100; `after = before + 1` → el aplicado; sin cambio → el que ya tenía. Una
  respuesta `duplicate` (sin esos campos) no cambia nada.
- Error de conexión del lado de un jugador (sin `leave`): las otras copias reportan su `leftAtFrame` → `/ingest/match` con
  `leftAtFrame` y `exit:"disconnect"` (con el backend del emparejador); si la pelea queda sin resultado, la penalización
  `abandon` de siempre. Las dos cortan la racha en el backend. Probado en `test/rachajuego13.test.mjs`.

### Salas sin espectadores: el reparto en tandas (parte rachajuego13, C)
- La copia emisora que declara `caps:["feedq"]` recibe en `start` (y `session`) `feed: {next, live}`. `live:false` = nadie
  mira (nadie esperaba en la sala al empezar): el juego GUARDA los mensajes del reparto (cerrados a 240 cuadros, nunca de
  30) y los manda en tandas cada 60 s (`BT3_FEED_QUIET`, pruebas), el último de cada tanda con `"e":1`. El Worker, al ver
  `e:1`, escribe ya la fila `fd:` con lo pendiente (el objeto puede dormirse entre tandas sin perder historia).
- Cuando alguien empieza a mirar (`watch`) el Worker manda a la emisora `{"t":"feedPace","live":true}`: la emisora manda
  enseguida lo guardado y sigue como antes (2 por segundo). El que entró tarde recibe la historia (`feedBulk`) y después lo
  guardado como `feed` normal, contiguo. Cuando deja de mirar el último (`unwatch`, cierre del socket):
  `{"t":"feedPace","live":false}`. Solo se avisa en un cambio.
- Una emisora sin `feedq` (juego viejo): `start.feed` sin `live`, nunca `feedPace`: manda siempre como antes. Un juego
  nuevo con un Worker viejo: sin `live` = en vivo, como antes.
- Topes: los mismos (6000 caracteres, 240 cuadros, 40 mensajes cada 10 s: una tanda de 60 s son ~15 mensajes).

Pruebas: `test/rachajuego13.test.mjs`.

## 22. Integridad / anti-trampas (parte antitrampas14; numerada 22 en la integración 14)

Decisiones del dueño del 2026-12-04 (`tagteam_pc_port/ONLINE_DECISIONS.md`, `ANTITRAMPAS_RECON.md`); contrato del backend:
`bto-back/TAGTEAM_API.md` sección 13. **Todo depende del bloque `integrity` de `GET /tagteam/ingest/mm/config`** (caché
60 s por instancia, el mismo pedido que ya hace el Hub): con un backend viejo (sin el bloque) el Worker hace exactamente lo
de antes y no manda ningún campo nuevo. Cada interruptor se apaga desde el panel, sin redeploy.

### Bloque `integrity` (lo que lee el Worker)
`{v:1, majority, resultWaitBothTeams, pcLink, rankedBuilds:{enabled, builds[], fps[]}}`. Se **congela al empezar cada
sesión** (como las etiquetas): una sesión en curso no cambia de regla a mitad.

### A2 — mayoría estricta ("3 contra 1")
- Los informes se agrupan por (resultado canónico, `hash` del resumen). Todos iguales = `ok` como siempre.
- Con `majority`: un grupo con **la mayoría estricta de los informes** (3 de 4, 2 de 3), al menos 2 copias, sin `desync`
  declarado y con copias de **los dos equipos** (siempre en la sala del emparejador; en una sala por código, cuando los
  informes son de los dos equipos) cierra la pelea `ok` con su resultado: `fightDone.status:"ok"`, sin banderas de problema,
  y al backend `verdict:"majority"` + `minority:[{slot, fields}]` (`fields` ⊂ `winnerTeam durationSec map players series
  summary desync hash`). La copia en minoría **no** recibe castigo: recibe el resultado de la mayoría; el backend la marca.
- 2 contra 2, 1-1-1-1, una mayoría de un solo equipo o una mayoría que declara `desync` = `mismatch` (anulada, como antes).
- Caso límite decidido: ranked, 3 informes (uno del equipo 1 se fue), A y B (equipo 0) contra C (equipo 1) = **anulada**: dos
  compañeros no pueden certificarse la victoria contra la única copia rival.
- Sin `majority`: igual que antes (`mismatch`), pero `minority` igual nombra a las copias fuera de una mayoría válida.
- `desync` en un 4 contra 0 sigue anulando (regla objetiva del dueño: desincronización = sin puntos). Lo que NO cierra esta
  parte: una copia que manda un chequeo de sincronía falso puede hacer que las honestas declaren `desync` (anulada; sin
  identificar quién). Queda para un digest más completo / la repetición re-simulable (recon §5b).

### A1 — detalle por copia a `/ingest/match`
Con `integrity.v >= 1`: `verdict` (`ok` | `majority` | `mismatch` | `single` | `single_team`), `reports:[{slot, ch (16 hex del
sha256 del resultado canónico), hash, winnerTeam, desync, durationSec, atS (segundos del servidor desde el "fight"),
minority}]`, `minority` (si hay) y `closedBy` (`all` | `wait` | `hard`).

### A3 — el reloj de 60 s
Con `resultWaitBothTeams`: los 60 s arrancan cuando **cada equipo de la pelea tiene un informe o no le queda nadie
conectado** (se fue / CPU). Antes arrancaban con el PRIMER `result`: una copia que mandaba su `result` a los pocos segundos
cerraba la pelea sola (`single` / `single_team`, anulada) y las honestas recibían `no_such_fight`. Si un equipo nunca
informa y sigue conectado, tope duro: comienzo de la pelea + 7200 s (el `durationSec` máximo) + 120 s (`closedBy:"hard"`).
Todas las copias que pueden informar ya informaron = se cierra en el acto, como siempre.

### A6 — solo builds oficiales en Ranked (APAGADO de fábrica)
Con `rankedBuilds.enabled` y una lista no vacía, el Hub compara el `game.build` (commit; un prefijo de 7+ hex de uno de la
lista, o la lista de él) y/o `game.fp` (huella) del `hello`: fuera de la lista, el `welcome` trae `ranked:{enabled:false,
why:"build_not_ranked"}` y un `search` ranked contesta `error ranked_off` con `reason:"build_not_ranked"` (el juego de hoy
muestra su cartel "Ranked is closed right now"; partida rápida y salas siguen). Un juego sin `game.build` (anterior a
rachajuego13) queda fuera de Ranked si la lista de commits está en uso. Apagado o listas vacías = sin chequeo.

### A7 — PC id hasheado
`hello.pch` (sección 3) → `verify-session {accessToken, pc}` (Match y Hub) con `pcLink`. El backend guarda solo su propio
hash con sal; `banned:true` si el admin baneó ese PC.

### A10 — dos claves de ingesta
`TAGTEAM_INGEST_KEY` (vigente) y, solo durante una rotación, `TAGTEAM_INGEST_KEY_PREV` (anterior): un pedido al backend que
vuelve 401 por la clave se reintenta una vez con la otra, y la que anduvo se recuerda 10 min por instancia; la ruta
`/v1/hub/admin/queue` acepta las dos. Procedimiento paso a paso: `TAGTEAM_API.md` §13.7.

Pruebas: `test/antitrampas14.test.mjs`.

## 23. TV de repeticiones (parte tv15; opcional, capacidad `"tv"`)

Las mejores peleas Ranked de la semana se pueden mirar en el juego (TAGTEAM_API.md sección 14). Cada copia graba las
entradas confirmadas de los 4 mandos de toda la sesión (memoria del programa, nunca el estado del juego); si el backend
elige la pelea, UNA copia sube el archivo con una URL firmada y el backend lo valida contra el hash que acordaron las 4.

- `hello.caps` con `"tv"`: la copia entiende lo de abajo. Sin la capacidad no recibe `tvUpload` (una copia vieja nunca
  manda `result.tv`).
- `result` (juego -> punto de encuentro) agrega, **fuera de `r`** (no entra en `contentHash`: nunca cambia ni anula un
  resultado): `"tv": { "h": "<64 hex: sha256>", "e": <cuadros> }` = el sha256 de los 4 mandos (18 bytes cada uno, lugar
  0..3) de cada cuadro `0..e-1` de la sesión, donde `e` es el cuadro en que cerró la pelea. Uno mal formado se ignora.
- El punto de encuentro lee el bloque `tv` de `GET /ingest/mm/config` al empezar la sesión (como `integrity`) y lo congela
  solo en salas Ranked del emparejador con `tv.enabled`. Con eso, en `/ingest/match` manda `tvInputs: {hash, frames}`
  SOLO si la pelea dio `ok` sin mayoría ni minoría y las 4 copias mandaron el mismo `tv`. Un backend sin el bloque nunca
  recibe el campo.
- `fightDone` agrega `"mid": "<matchId>"` en esas salas (el juego lo usa con `GET /me/tv/uploads`).
- La respuesta de la ingesta puede traer `tv: {want, id, uploadUrl, maxBytes, expiresAt, uploaderSlot}`. Entonces UNA
  copia conectada con `"tv"` (la de `uploaderSlot`, o si no está la de lugar más bajo) recibe
  `{"t":"tvUpload","n":<número de pelea del juego>,"id","url","maxBytes","expiresAt"}`. La URL no se guarda ni se loguea.
  Si nadie está conectado no se manda nada: el juego, de vuelta en el menú, pregunta `GET /tagteam/me/tv/uploads`.
- Sin costo de Durable Objects: son campos de mensajes que ya existían y un mensaje saliente por pelea elegida.
