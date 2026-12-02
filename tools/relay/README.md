# tagteam-relay: punto de encuentro de la sesión online de 4 (parte 273, D2; probado contra el backend real en 273b)

Worker de Cloudflare con tres Durable Objects (SQLite, plan gratis):
- **`Match`**: una sesión por código de lobby de 5 caracteres, o una sala que armó el emparejador (parte W1);
- **`Gate`**: límites por IP;
- **`Hub`** (parte W1): el emparejador de ranked y partida rápida, una sola instancia global.

Las 4 copias del juego se encuentran acá, reciben slot, clave de sesión, direcciones de los otros, credenciales TURN y el
instante de los golpes de perforación. Después juegan directo (o por TURN). El Worker manda los resultados al backend de
BTLeague (`bto-back`, contrato `TAGTEAM_API.md`).

Parte C1: a las copias que lo piden (`caps` en el `hello`) les pasa lo que lleva puesto cada slot en cada pelea (pedido
`/tagteam/ingest/cosmetics/session` del backend) y el Zeni que ganó cada jugador (respuesta de `/tagteam/ingest/match`).
El juego de hoy no lo pide y sigue recibiendo lo mismo. Detalle: PROTOCOL.md sección 9.

Parte W1: emparejador (`/v1/hub`): colas de ranked (balance por puntos con la ventana que se abre con el tiempo) y de
partida rápida (orden de llegada), grupos de 2 (por código o por invitación por apodo, W1b: PROTOCOL.md sección 11), "Match found" con aceptar en 10 s, y la sala de cada partida
(`/v1/match/<ID>`) con equipos, modo y reglas del servidor y un pase de un solo uso por copia. Rutas nuevas: el juego de
hoy no las usa y sus salas por código siguen igual. Detalle: PROTOCOL.md sección 10; diseño y decisiones:
`tagteam_pc_port/MATCHMAKER_RECON.md` ("Parte W1").

Parte C-T: reglas de las etiquetas de fin de partida. El Worker lee `GET /tagteam/public/tags` del backend (caché 60 s,
última tabla buena si el backend no contesta), las congela al empezar cada sesión, las pone en `start` (forma compacta,
solo a copias con `caps` `tags`: el juego de hoy recibe el mismo `start` de siempre) y manda su versión con cada pelea
(`tagsVersion` en `/ingest/match`). Sin tabla, nada de eso y la sesión sigue igual. Detalle y tamaños medidos contra el
tope de tokens del juego: PROTOCOL.md sección 13.

- Protocolo completo: [PROTOCOL.md](PROTOCOL.md).
- La sonda R0 (`tools/relay_probe/`) queda aparte, sin cambios.

## Pruebas (sin red, sin cuenta)
```
cd tools/relay
npm test          # = node --test test/*.test.mjs
```
Usan un Durable Object simulado (almacenamiento, alarmas y WebSockets en memoria), un reloj falso, un backend falso (con
las mismas respuestas que el real: cuerpos de error de NestJS, 401 de la clave, 400 de validación) y una API TURN
falsa. Todos los secretos son sintéticos. Hasta W1b, 128 pruebas: 51 de antes (273/273b/C1), 43 del módulo de historiales
(`test/ranked_history.test.mjs`, copiado de `tagteam_pc_port/ranked_history`), 6 de las reglas puras del emparejador
(`test/mm.test.mjs`) 22 del Hub y sus salas (`test/hub.test.mjs`; W1d: tope de 3 peleas en ranked, sin tope en quick y
`maxFights` ausente en quick) y 6 de la invitación por apodo (`test/invite.test.mjs`), con
`test/mmfakes.mjs` ( un backend falso que cumple el
contrato del emparejador de B1, incluida la regla de 3 faltas = 5 min e `invite-check`). Después: 7 del panel de la cola
(parte Q, 135 en total) y **11 de las etiquetas** (parte C-T, `test/tags.test.mjs`: forma compacta y tamaños, `start` con
y sin capacidad, caché, backend caído / sin la ruta, versión congelada, `tagsVersion` en la ingesta, sala del
emparejador): 146 pruebas. Después: **6 del par de muñecas** (`test/pair.test.mjs`: ids `<24 hex>:L` / `:R`, sufijos inválidos, mayúsculas, parte incoherente, 4 jugadores con las dos manos y todo puesto en el peor tamaño de URL): **152 pruebas**.

## Probar en local con el runtime real (sin cuenta, sin login)
```
npm install                      # instala wrangler 4.168.0 (devDependency fijada) dentro de esta carpeta
npx wrangler dev --local --port 8787 --var DEV_ALLOW_GUESTS:1
node client/sim4.mjs --url ws://127.0.0.1:8787              # 4 jugadores invitados: lobby, start, rutas, pelea, cierre
node client/sim4.mjs --url ws://127.0.0.1:8787 --mismatch --leave
```
Opciones del simulador: `--mismatch`, `--leave`, `--mixed` (un enlace por TURN), `--odd-version V` / `--odd-fp HEX` (la
copia 3 distinta: tiene que ser rechazada), `--series 3`, `--summary '<json>'`, `--fight-ms N`, `--probe` (solo crea el
lobby y dice `hello`: para ver mantenimiento, versión mínima, cuenta baneada...). Sale con código 2 si algún jugador
recibió un `error` (lo imprime como `RESULT error <código>`).
Parte C1: `--caps` (las 4 copias declaran `cosmetics` y `zeni`; imprime por copia y por slot lo que recibió, sin claves ni
URLs, y el Zeni de cada una; termina con `RESULT c1 ok`), `--verify-files <origen de la API>` (con `--caps`: baja cada
archivo de los otros slots, comprueba `sha256Cipher`, lo descifra con AES-256-GCM y comprueba `sha256`; solo imprime
cuántos dieron bien), `--zeni-wait MS`.

Contra un backend local (lo que se hizo en la parte 273b, con valores sintéticos): `--var TAGTEAM_BACKEND_URL:http://127.0.0.1:<puerto>`
y `--var TAGTEAM_INGEST_KEY:<la misma clave sintética del backend>`; para TURN sin Cloudflare, `--var TURN_API_BASE:http://127.0.0.1:<puerto>`
apuntando a un simulador local de la API (solo se aceptan 127.0.0.1/localhost). Para ver el Zeni de una pelea "ranked"
contra ese backend local: `--var DEV_LOBBY_RANKED:1` (con una URL https se ignora).

### Tope de peleas: solo ranked (parte W1d, decisión del dueño 2026-11-27)
- **Ranked**: un match = hasta `maxFights` peleas (3: la primera + 2 revanchas; `matchmaking.maxFightsPerMatch` del
  backend). La 4.ª la rechaza la sala (`error fight_limit`) y, si llegara al backend, no existe (no suma nada). El juego:
  al terminar la pelea número `maxFights` no ofrece revancha ni selección de personaje, solo volver al menú online.
- **Quick**: sin tope, revanchas ilimitadas (no hay puntos).
- Contrato con el juego: `maxFights` es un entero **solo en ranked** (`matched`, `welcome.mm`, `start.mm`,
  `session.mm`); en quick la clave **no está** (ni `0` ni `null`). Ver PROTOCOL.md, "La sala del emparejador".
  (`welcome.cfg.maxFights` del Hub, antes de elegir modo, es el tope de ranked.)

### Emparejador en local (parte W1; sin cuenta, sin login, backend falso)
```
node client/fakebackend.mjs --port 8796                     # backend FALSO solo en 127.0.0.1 (clave sintética)
npx wrangler dev --local --port 8787 --var TAGTEAM_BACKEND_URL:http://127.0.0.1:8796 ^
     --var TAGTEAM_INGEST_KEY:fake-ingest-key-w1-0001 --var DEV_HUB_STATS:1
node client/simmm.mjs --url ws://127.0.0.1:8787 --n 4 --mode ranked --backend http://127.0.0.1:8796
node client/simmm.mjs --url ws://127.0.0.1:8787 --n 8 --mode quick                  # 2 salas a la vez
node client/simmm.mjs --url ws://127.0.0.1:8787 --n 5 --mode ranked --decline 3     # no acepta: falta + vuelta a la cola
node client/simmm.mjs --url ws://127.0.0.1:8787 --n 8 --mode ranked --slow --conn good   # sala cerrada por latencia
node client/simmm.mjs --url ws://127.0.0.1:8787 --n 8 --mode ranked --invite      # W1b: 4 grupos por invitación por apodo
```
Termina con `RESULT mm ok`. Imprime por copia los mensajes que mandó al Hub y a la sala, la espera, los contadores del Hub
(`/v1/hub/stats`, solo con `DEV_HUB_STATS=1`) y lo que recibió el backend falso (penalizaciones, partidas con
`sessionId` / `fightIndex`). Avisos: desde una misma IP el Hub acepta 30 conexiones cada 10 min (cada corrida de 8 usa 8);
la primera vez wrangler baja `cf.json` (la ubicación falsa de `request.cf`) y la primera conexión puede tardar.
`fakebackend.mjs --no-mm` simula un backend sin las rutas del emparejador (ranked se niega con `ranked_unavailable`, quick
sigue y la ingesta no lleva los campos de B8).

### Emparejador contra el backend REAL compilado en local (parte W1c)
`client/e2e_real.mjs` recorre el emparejador de punta a punta contra **bto-back compilado en local** (nunca producción: se
niega con un backend https). Necesita, todo con valores sintéticos y sin `.env`:
1. Un Mongo descartable en Docker en replica set (`docker run -d --name bt3-<algo>-mongo -p 127.0.0.1:<puerto>:27017
   mongo:6.0 --replSet rs0 --bind_ip_all` + `rs.initiate`).
2. El backend (`git archive` de bto-back, `tsc -p tsconfig.build.json`, `src/tagteam/data/*.json` copiados a `dist`, una
   carpeta con un enlace `src` → `dist` en `NODE_PATH`) con `TAGTEAM_MONGO_URI`, `MONGO_URI`, `TAGTEAM_INGEST_KEY`,
   `JWT_SECRET`, `GOOGLE_CLIENT_ID`, `FRONTURL` y el admin inicial (`ADMIN_USERNAME` / `ADMIN_PASSWORD` / `ADMIN_EMAIL`),
   todos inventados.
3. El Worker: `npx wrangler dev --local --port 8787 --var TAGTEAM_BACKEND_URL:http://127.0.0.1:<puerto del backend>
   --var TAGTEAM_INGEST_KEY:<la misma> --var DEV_NO_GATE:1 --var DEV_HUB_STATS:1` (`DEV_NO_GATE` porque todas las copias
   simuladas salen de 127.0.0.1; solo vale con un backend http local).
4. `node client/e2e_real.mjs --url ws://127.0.0.1:8787 --api http://127.0.0.1:<puerto> --key <clave> --jwt-secret
   <JWT_SECRET> --admin <usuario>:<clave> --mongo-container <contenedor> --db <base del Tag Team> [--only s1,s4]`.
   Crea 37 cuentas por la API de admin (4 con el flujo de dispositivo real), siembra puntos en `tt_stats` y sesiones en
   `tt_sessions` con `docker exec ... mongosh`, y corre 9 escenarios: s1 ranked 4 con 3 peleas y tope, s2 ranked 8, s3 quick
   8, s4 grupo por código y por invitación por apodo (bloqueo, baneada, amistad), s5 faltas de aceptar y cooldown, s6
   penalizaciones del selector y latencia, s7 rendirse contra abandono, s8 cuentas dev, s9 "tu top" y mínimo de 5. Sale 0
   si pasan todos los chequeos. Resultados de la parte W1c: `tagteam_pc_port/MATCHMAKER_RECON.md` "Parte W1c".
   W1d agrega: `maxFights` 3 en ranked y ausente en quick, la 4.ª pelea ranked ingresada directo sin tocar ninguna
   estadística (contadores, temporada, victorias, puntos, Zeni, partidas recientes), 5 peleas quick en la misma sala, y
   las marcas de colusión (filtro `kind` del servidor, nicks, `expireAt` a 30 días, export, y el TTL real de Mongo con
   una marca vencida a propósito y `ttlMonitorSleepSecs` 1 **solo en el Mongo descartable**). Se niega a correr si
   `--api` no es `http://127.0.0.1:<puerto>` o `--url` no es `ws://127.0.0.1:<puerto>`. Resultados: "Parte W1d".

### Panel de admin de la cola (parte Q; solo lectura)
`GET /v1/hub/admin/queue` con `X-TagTeam-Key: <TAGTEAM_INGEST_KEY>` devuelve una foto de la cola en vivo (colas, esperas,
ventana vigente, entradas con nick / puntos / letra, partidas esperando aceptar, salas en curso con sus peleas), sin ids
de cuenta, IP, tokens ni pases (PROTOCOL.md sección 12). Solo la llama el backend (`GET /tagteam/admin/mm/queue`), que
cachea 5 s; la URL del Worker se carga en el panel de configuración del emparejador (`matchmaking.relayUrl`). **No
necesita secretos ni variables nuevas**: usa la `TAGTEAM_INGEST_KEY` que el Worker ya tiene. Probar en local:
```
npx wrangler dev --local --port 8787 --var TAGTEAM_BACKEND_URL:http://127.0.0.1:8796 --var TAGTEAM_INGEST_KEY:fake-ingest-key-w1-0001
curl -H "x-tagteam-key: fake-ingest-key-w1-0001" http://127.0.0.1:8787/v1/hub/admin/queue
```
Costo: 1 pedido al Worker + 1 al Hub por consulta, y +1 pedido interno al Hub por pelea de una sala del emparejador
(el contador de peleas del panel).

---

## Despliegue (lo hace el dueño; ningún agente)

Usá la cuenta de Cloudflare de siempre (la de `relay-probe`). Conviene hacerlo fuera de horario de juego.

### 1. Instalar y entrar
En una terminal, dentro de `tools\relay`:
```
npm install
npx wrangler login
```
`login` abre el navegador para autorizar a wrangler en tu cuenta. Si ya lo hiciste para `relay-probe`, no pide nada.

### 2. Desplegar
```
npx wrangler deploy
```
- Crea el Worker `tagteam-relay` y los Durable Objects `Match` y `Gate` (migración `v1`, SQLite: el único tipo del plan
  gratis).
- Al final muestra la URL: `https://tagteam-relay.<tu-subdominio>.workers.dev`. Anotala.
- `wrangler.toml` ya viene listo: `DEV_ALLOW_GUESTS = "0"` (nadie entra sin cuenta), `FORCE_TURN_ONLY = "0"`,
  `LIVE_ROUTE_MIXED = "1"` (el backend real acepta `route: "mixed"`). No tiene ningún secreto ni el id de tu cuenta.

### 3. Cargar los 4 secretos
Cada comando pide el valor y lo guarda en Cloudflare (cifrado); no queda en ningún archivo. Pegá el valor y Enter.
```
npx wrangler secret put TAGTEAM_BACKEND_URL
npx wrangler secret put TAGTEAM_INGEST_KEY
npx wrangler secret put TURN_KEY_ID
npx wrangler secret put TURN_KEY_API_TOKEN
```
De dónde sale cada uno:
- `TAGTEAM_BACKEND_URL`: la URL base del backend de BTLeague en Render, **sin barra al final** y con `https://`
  (por ejemplo `https://<tu-backend>.onrender.com`). Es la misma que usa la web para la API.
- `TAGTEAM_INGEST_KEY`: **exactamente el mismo valor** que la variable `TAGTEAM_INGEST_KEY` del servicio en Render
  (Render → tu servicio → Environment). Si alguna vez la cambiás, cambiala en los dos lados: mientras no coincidan, el
  Worker rechaza a los jugadores con `server_not_configured` y guarda los informes pendientes (los reintenta hasta 48 h;
  no se pierden).
- `TURN_KEY_ID` y `TURN_KEY_API_TOKEN`: los de la clave TURN de Cloudflare Realtime que ya creaste para `relay-probe`
  (panel de Cloudflare → Realtime → TURN Server: el "Turn Token ID" y el "API Token"). Si no guardaste el API Token,
  creá una clave nueva ahí y usá la nueva.

Los secretos se aplican solos al Worker desplegado (no hace falta volver a desplegar).

### 4. Comprobar
1. En el navegador: `https://tagteam-relay.<tu-subdominio>.workers.dev/v1/time` → tiene que mostrar
   `{"serverTime": ...}` (un número). La raíz `/` muestra una línea de texto.
2. Prueba de humo con cuentas de prueba (opcional, recomendada la primera vez). Hacen falta cuentas Tag Team que puedan
   iniciar sesión en la web (invitadas, con nick). Para cada una sacás un token con el mismo flujo de dispositivo que va a
   usar el juego:
   ```
   node client/token.mjs --api https://<tu-backend>.onrender.com
   ```
   Muestra un código y un enlace: abrilo, entrá con esa cuenta de prueba y aprobá. El comando imprime el token
   (dura 10 minutos; no se guarda en ningún lado).
   - **Con 1 cuenta** (comprueba token, reglas del backend y TURN):
     ```
     node client/sim4.mjs --url wss://tagteam-relay.<tu-subdominio>.workers.dev --tokens <token1> --probe
     ```
     Tiene que decir `turn: yes` y `RESULT welcome slot 0 ...`.
   - **Con 4 cuentas distintas** (sesión completa, pelea e ingesta): sacá los 4 tokens (con 4 navegadores o ventanas
     privadas, uno por cuenta) y antes de que pasen 10 minutos:
     ```
     node client/sim4.mjs --url wss://tagteam-relay.<tu-subdominio>.workers.dev --tokens <t1>,<t2>,<t3>,<t4>
     ```
     Tiene que terminar con `fight 1: ok (4 copies)  matchId cf-...-1`. En el panel de admin del Tag Team, en
     partidas, aparece esa partida (casual / lobby, sin puntos), y en calidad de conexión las 6 parejas.
   - Si Render estaba dormido, vas a ver líneas `wait ...` durante hasta 1 minuto y medio: es normal.
   - Errores posibles: `server_not_configured` (falta un secreto o la clave de ingesta no coincide con la de Render),
     `bad_session` (token vencido: sacá otro), `maintenance` / `version_too_old` (lo que dice el panel de admin).
   - Desde una misma PC se pueden crear como mucho 30 lobbies por hora (límite anti-abuso del Worker).

### 4b. Actualizar a la parte C1 (cosméticos y Zeni) si el Worker ya estaba desplegado
No hay secretos nuevos ni migración nueva (los Durable Objects son los mismos): los 4 secretos que ya cargaste siguen.
1. En `tools\relay` de esta rama: `npm install` (si no lo hiciste en esta carpeta) y
   ```
   npx wrangler deploy
   ```
   Corta los WebSockets abiertos (hacelo sin partidas en curso).
2. Comprobar sin ver ningún secreto:
   - `https://tagteam-relay.<tu-subdominio>.workers.dev/v1/time` → `{"serverTime": ...}`.
   - `npx wrangler secret list` → tienen que figurar los 4 NOMBRES (`TAGTEAM_BACKEND_URL`, `TAGTEAM_INGEST_KEY`,
     `TURN_KEY_ID`, `TURN_KEY_API_TOKEN`); wrangler nunca muestra los valores.
   - `npx wrangler deployments list` → el despliegue nuevo arriba, con la hora de recién.
   - Con 4 cuentas de prueba (como el paso 4): `node client/sim4.mjs --url wss://tagteam-relay.<tu-subdominio>.workers.dev
     --tokens <t1>,<t2>,<t3>,<t4> --caps --verify-files https://<tu-backend>.onrender.com`. Tiene que mostrar 4 líneas
     `cosmetics` (o más) por copia (`ok` o `none`; si alguna cuenta de prueba tiene algo equipado en cualquier personaje,
     el slot de esa cuenta muestra los ítems y `files checked: N/N`), después `fight 1: ok`, una línea `zeni` por copia (en el lobby
     por código, casual: `applied false delta 0 balanceAfter null`) y `RESULT c1 ok`. No imprime claves ni URLs.
   - Sin `--caps` (como el juego de hoy) todo sigue igual que antes y el backend no recibe ningún pedido de cosméticos.

### 4c. Actualizar a la parte W1 (emparejador) si el Worker ya estaba desplegado
Hace falta el backend con la parte **B8** desplegado antes (rutas `/tagteam/ingest/mm/profile`, `/mm/config`, `/penalty`;
sin ellas el emparejador anda igual pero **ranked queda apagado** y quick sigue). No hay secretos nuevos. Hay una
**migración nueva** (`v2`: crea el Durable Object `Hub`), que wrangler aplica sola al desplegar.
1. En `tools\relay` de esta rama (`mm`): `npm install` (si hace falta) y
   ```
   npx wrangler deploy
   ```
   Al final tiene que listar los tres Durable Objects (`MATCH`, `GATE`, `HUB`). Corta los WebSockets abiertos: hacelo sin
   partidas en curso.
2. Comprobar sin ver ningún secreto:
   - `https://tagteam-relay.<tu-subdominio>.workers.dev/v1/time` → `{"serverTime": ...}`.
   - `npx wrangler deployments list` → el despliegue nuevo arriba. `npx wrangler secret list` → los mismos 4 nombres.
   - `https://tagteam-relay.<tu-subdominio>.workers.dev/v1/hub/stats` → `{"error":"not_found"}` (los contadores están
     apagados en producción: `DEV_HUB_STATS = "0"`).
   - Con 4 cuentas de prueba (tokens con `client/token.mjs`, como en el paso 4), antes de que pasen 10 minutos:
     ```
     node client/simmm.mjs --url wss://tagteam-relay.<tu-subdominio>.workers.dev --tokens <t1>,<t2>,<t3>,<t4> --mode quick
     ```
     Tiene que terminar con `RESULT mm ok` (4 copias `ok room 1`). En el panel de admin aparece la partida casual / quick.
     Con `--mode ranked` aparece como ranked **y da puntos y Zeni de verdad** a esas 4 cuentas: usá cuentas de prueba
     marcadas dev si no querés eso (dev solo empareja con dev, y una partida dev no da puntos).
   - Las salas por código siguen igual: `node client/sim4.mjs --url wss://... --tokens <t1>,<t2>,<t3>,<t4>` como en el paso 4.
3. Configuración del emparejador: en el panel de admin (B8, `tt_config.matchmaking`): ventana, aceptar, faltas, peleas por
   match, ranked / quick apagables. El Worker la lee cada 60 s.

### 4d. Actualizar a la parte C-T (etiquetas) si el Worker ya estaba desplegado
Hace falta el backend con la parte C-T desplegado **antes o junto** (bto-back: `GET /tagteam/public/tags` y el campo
`tagsVersion` de `/ingest/match`). Si el backend tiene la ruta pero no el campo, rechazaría cada partida con 400 y el
Worker la descartaría (regla del contrato: un 4xx no se reintenta). Sin secretos, variables ni migraciones nuevas.
`npx wrangler deploy` y comprobar: `https://<backend>/tagteam/public/tags` contesta la tabla; una partida de prueba aparece
en el libro mayor del panel con su versión de reglas. El juego de hoy no manda `caps` `tags`: su `start` no cambia.

### 5. Cambiar una variable
Editar `[vars]` en `wrangler.toml` y volver a `npx wrangler deploy`:
- `DEV_ALLOW_GUESTS = "1"`: permite entrar sin cuenta (token `guest`, no se informa nada al backend). Solo para una
  prueba; volver a `"0"`.
- `FORCE_TURN_ONLY = "1"`: todo por TURN sin tocar el backend. Para emergencias; el interruptor normal es `turnOnly`
  del panel de admin (tarda hasta ~45 s en aplicarse: 30 s de caché del Worker + 15 s del backend).
- `LIVE_ROUTE_MIXED`: dejar en `"1"`.
- `DEV_HUB_STATS` y `DEV_NO_GATE`: dejar en `"0"` (solo pruebas locales; `DEV_NO_GATE` además se ignora con un backend
  https).

### Avisos
- Un despliegue corta los WebSockets abiertos. Las partidas siguen por UDP, pero los clientes tienen que reconectar el
  canal de control.
- La URL del Worker va en la build de prueba del juego (parte D3). El juego no lleva ninguna clave.

### Qué no se pudo verificar sin Cloudflare real (parte 273b)
- **TURN real**: en local las credenciales salieron de un simulador de la API de Cloudflare; nunca se pidió una
  credencial real ni pasó tráfico por TURN. Lo comprueba el paso 4 (`turn: yes`) y la sonda R0.
- **Límites del plan gratis**: pedidos por día del Worker, filas/almacenamiento y duración de los Durable Objects, CPU
  por pedido. El cálculo de mensajes está en PROTOCOL.md (18 mensajes por sesión de una pelea), pero no se midió en
  Cloudflare.
- **WebSockets largos**: en local las sesiones duraron segundos. No se probó una sesión de horas, la hibernación real
  del Durable Object entre mensajes, ni el `ping`/`pong` automático contra cortes de NAT o proxies.
- **IP real de los jugadores** (`cf-connecting-ip`): en local siempre fue `127.0.0.1`; el aviso de "misma red" (LAN) y
  las IP guardadas para el admin dependen de ese encabezado en Cloudflare.
- **Render dormido de verdad**: se probó un backend apagado y vuelto a encender (los informes llegaron después, sin
  perderse), no el tiempo real de despertar de Render.
