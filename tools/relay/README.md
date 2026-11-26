# tagteam-relay: punto de encuentro de la sesión online de 4 (parte 273, D2)

Worker de Cloudflare con dos Durable Objects (SQLite, plan gratis):
- **`Match`**: una sesión por código de lobby de 5 caracteres;
- **`Gate`**: límites por IP.

Las 4 copias del juego se encuentran acá, reciben slot, clave de sesión, direcciones de los otros, credenciales TURN y el
instante de los golpes de perforación. Después juegan directo (o por TURN). El Worker manda los resultados al backend de
BTLeague.

- Protocolo completo: [PROTOCOL.md](PROTOCOL.md).
- La sonda R0 (`tools/relay_probe/`) queda aparte, sin cambios.

## Pruebas (sin red, sin cuenta)
```
cd tools/relay
node --test test/match.test.mjs test/worker.test.mjs
```
Usan un Durable Object simulado (almacenamiento, alarmas y WebSockets en memoria), un reloj falso, un backend falso y una API
TURN falsa. Todos los secretos son sintéticos.

## Probar en local con el runtime real (sin cuenta, sin login)
```
npm install                      # instala wrangler 4.168.0 (devDependency fijada) dentro de esta carpeta
npx wrangler dev --local --port 8787 --var DEV_ALLOW_GUESTS:1
node client/sim4.mjs --url ws://127.0.0.1:8787              # 4 jugadores invitados: lobby, start, rutas, pelea, cierre
node client/sim4.mjs --url ws://127.0.0.1:8787 --mismatch --leave
```

## Despliegue (lo hace el dueño; ningún agente)
Cuenta de Cloudflare de siempre (la de `relay-probe`).
1. `cd tools/relay` y `npm install`.
2. `npx wrangler login` (si no hay sesión).
3. `npx wrangler deploy`
   - crea el Worker `tagteam-relay` y los Durable Objects `Match` y `Gate` (migración `v1`, SQLite);
   - muestra la URL `https://tagteam-relay.<subdominio>.workers.dev`.
4. Cargar los secretos. Cada comando pide el valor; no se escribe en ningún archivo.
   - `npx wrangler secret put TAGTEAM_BACKEND_URL`: la URL base del backend de BTLeague, sin barra final (la de Render, por
     ejemplo `https://<tu-backend>.onrender.com`).
   - `npx wrangler secret put TAGTEAM_INGEST_KEY`: **el mismo valor** que `TAGTEAM_INGEST_KEY` en Render.
   - `npx wrangler secret put TURN_KEY_ID`: la clave TURN, la misma que se cargó en `relay-probe`.
   - `npx wrangler secret put TURN_KEY_API_TOKEN`: ídem.
5. Variables en `wrangler.toml` (`[vars]`), todas apagadas por defecto:
   - `DEV_ALLOW_GUESTS = "1"`: permite entrar sin cuenta (token `guest`). Solo para una prueba; volver a `"0"`.
   - `FORCE_TURN_ONLY = "1"`: todo por TURN sin tocar el backend. Para emergencias; el interruptor normal es
     `turnOnly` del panel de admin.
   - `LIVE_ROUTE_MIXED = "1"`: solo cuando el backend acepte `route: "mixed"`.
   - Cambiar una variable = editar y volver a `npx wrangler deploy`.
6. Comprobar: abrir `https://tagteam-relay.<subdominio>.workers.dev/v1/time` → `{"serverTime": ...}`.
   Opcional: `node client/sim4.mjs --url wss://tagteam-relay.<subdominio>.workers.dev --tokens t1,t2,t3,t4` con 4 tokens
   de 4 cuentas de prueba.

**Avisos**:
- Desplegar fuera de horario de juego: un despliegue corta los WebSockets abiertos. Las partidas siguen por UDP, pero los
  clientes tienen que reconectar el canal de control.
- La URL del Worker va en la build de prueba del juego (parte D3). El juego no lleva ninguna clave.
