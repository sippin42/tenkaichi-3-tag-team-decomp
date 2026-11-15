# AI_TARGET_SWITCH — cuándo y cómo la CPU cambia de objetivo en Tag Team (parte 101, reconocimiento + propuesta)

Fecha: 2026-11-15. Base: rama `tagteam` de `decomp\build_clone`, commit 9e35585 (p100). **No se cambió nada de
juego en esta parte.** Marcas: **[VERIFICADO]** = leído en el código del port (o en las notas de la ISO, citado) o
medido por traza; **[INFERIDO]** = deducción sin traza/captura propia.

Unidades: 30 cuadros de pelea = 1 s en el port (BT3_FUSION_FRAMES 900 = 30 s). Luchadores 0-3, equipo = f % 2,
compañero = f ^ 2.

---

## 1. Cómo se elige y cambia el objetivo HOY

### 1.1 Port (PC)

**Estado** [VERIFICADO] `port/src/bt3_tagteam.c`:
- `static int sTarget[4]` (-1 = ninguno): objetivo elegido. Se escribe SOLO en:
  - `Bt3TagTeam_ResetTargets()` (inicio de pelea; hooks de test `BT3_TEST_TARGETS`, `BT3_TEST_TARGET0/2`);
  - `Bt3TagTeam_CycleTarget(i)` = L3 del jugador (al SOLTAR L3 sin R3, `btl_input.c:581`);
  - `Bt3TagTeam_SetPair(a,b)` (agarre / rush que conecta `btl_char_hit.c:493`, `btl_char_coll_b.c`; choque
    `btl_char_flag_clash.c:860`): objetivos mutuos + secuencia `sSeqPartner` (mínimo 60 cuadros);
  - `Bt3TagTeam_CounterPair(def,atk)` (Contra Z / guerra de vanish, `btl_char_hit.c:299/755`): mutuos + `sWarHold` 30;
  - `Bt3TagTeam_StartAssist(a,ally,enemy)` (asistencia de choque): el asistente apunta al enemigo del choque.
- **Nadie borra `sTarget` al morir / ser absorbido.** El objetivo efectivo lo resuelve cada lectura:

**`Bt3TagTeam_GetOpponent(f)`** [VERIFICADO] (bt3_tagteam.c:886), en orden:
1. compañero de secuencia `sSeqPartner[f]` (aunque esté KO: la ulti termina sobre su víctima);
2. `sTarget[f]` si es enemigo y `!BtlChar_IsDead`;
3. el enemigo del mismo "slot" (0<->1, 2<->3) si vive;
4. el otro enemigo si vive;
5. ambos muertos: el del mismo slot (puntero válido).

Consecuencia [VERIFICADO por código]: como `sTarget` no se reescribe, **si el objetivo muere y luego es revivido
(p94), todos los que lo tenían como objetivo vuelven a él automáticamente** (incluida la CPU). Lo mismo tras una
defusión (el absorbido vuelve a tener vida) [INFERIDO: no trazado].

**Quién usa GetOpponent** [VERIFICADO]: la IA (ver 1.2), el agarre (`btl_char_hit.c:424`: agarra primero al
objetivo si está a <=100), la cámara de cuadrante (lock-on hacia el objetivo), el panel del rival en el HUD
(`hud_a.c:422`, `side 1 = GetOpponent(bank)`), y la dirección de golpes/rush/rayos del motor.

**L3 del jugador** [VERIFICADO] `CycleTarget`: siguiente enemigo vivo en orden de luchador. Rechazado mientras
`SeqMask(i) != 0` (secuencia/asistencia), `InOwnSequence(i)` (técnica, skill, rush, cámara con prioridad, demo
propia), `sTechLock[i] > 0` (desde que se aceptó la entrada de una técnica, p61) o `sWarHold[i] > 0`. Traza del
rechazo con `BT3_TRACE_RUSH`. **La CPU nunca llama a CycleTarget** [VERIFICADO: único llamador btl_input.c:581,
rama de pad].

### 1.2 La IA de la CPU en el port

[VERIFICADO] `src/battle/btl_ai_mgr.c` `BtlAiMgr_Update` (cada cuadro, por luchador `i`): salta ausentes y
`Bt3Match_NoAi(i)`; si la entrada es inyectada (CPU) y tiene parámetros:
`UpdateSightPair(objId, GetRealObjId(GetOpponent(i)))` -> `BtlAiSense_Update` -> `AiThink_Think` ->
`BtlAi_RunSeq` -> `BtlAi_SendInput`.

- **La IA NO tiene lógica propia de elección de objetivo** [VERIFICADO]. Su objetivo cambia solo por: muerte /
  absorción (fallback de GetOpponent), SetPair / CounterPair / asistencia, y la vuelta tras revivir.
- **Lecturas del oponente** [VERIFICADO]: p100 pasó las de `btl_ai_cond.c`, `btl_ai_mgr.c` y `btl_ai_seq.c` por
  `AI_OPP(o)` = `BtlAi_PortOpp` = objeto del objetivo real. **HALLAZGO NUEVO: `btl_ai_act.c` no se tocó en p100**
  (`git show 9e35585 --stat`) y conserva **19 lecturas `s->side ^ 1`** (`AiActSide.side` = id de objeto, comentado
  "side ^ 1 is the opponent"): `AIACT_GET_STATES` (estado del rival), `BtlAiSense_Update` (clase de estado del rival
  -> bits 0x10000/0x20000/0x40000/0x80000/0x100000 de situación; temporizador de aturdimiento; posición), progreso
  de técnica, atributo de ataque, velocidad, rotación, `IsBehindOpponent`, y `&gBtlAi->side[s->side ^ 1]` (el
  controlador del rival indexado por id de objeto). Con 4 luchadores, si el objetivo no es `objId ^ 1` (0 vs 3,
  1 vs 2, o tras KO/fusión), el **sentido** de la IA (qué cree que hace el rival: si está caído, aturdido, cargando,
  tirando un rayo) mira a OTRO luchador que su distancia/visión [INFERIDO efecto: no trazado; misma clase de bug
  que p100]. **Es prerrequisito de cualquier regla de cambio de objetivo** (si no, cambiar de objetivo cambia la
  distancia pero no lo que la IA "ve").
- **Árbol de decisión** [VERIFICADO] `btl_ai_cond.c` (comentario de `AiThink_Think`): cada cuadro listas de reglas
  7 -> 4 -> 0 -> {1,2,3,5,6,7}[plan.next]; cada regla se filtra por el grupo de situación (bits que escribe sense),
  condiciones ponderadas con tiradas `Rand_Range` (generador de la simulación, determinista), acción = hasta 4
  pasos (`BtlAiSeq_PushRule`). Ids de condición -> `D_002EDA70` -> tabla de funciones `D_002C4768`; tablas de
  columnas por personaje (`AiThRates`, tblA..F) como datos. Nivel `cpuLevel` 0..29 y `aiType` en `AiActSide`;
  parámetros del personaje en `param`.
- **No existe ninguna condición ni acción "objetivo"** en las tablas (el 1v1 original tiene un solo rival)
  [VERIFICADO: no hay función de condición/acción que lea o escriba objetivo; las acciones de R3 son
  transformación/fusión, igual que en la ISO, BUILD_NOTES "Parche 120"].

### 1.3 ISO (mod JP, estado final)

[VERIFICADO en `dbz3_sc-main\ghidra\index\BUILD_NOTES.md`]:
- **Parche 99 (`CAVE_AutoRetarget` v2)**: cada cuadro, objetivo muerto + rival vivo distinto -> reapunta; se
  POSPONE si muere a mitad de cinemática de súper o agarre; también para CPU. (El port lo cubre con el fallback de
  GetOpponent sin escribir; diferencia: la ISO reescribe, así que NO vuelve al revivido.)
- **Parche 29 / 34 / 77 / 82**: reapuntes al conectar agarre / ulti con cinemática / contra Z (= SetPair y
  CounterPair del port). El usuario eligió **NO reapuntar en golpes normales** (BUILD_NOTES ~1850).
- **Parche 120 (inyectado, "funciona muy bien" del usuario)**: una cueva por CPU y por cuadro, antes de
  `ComManager::step`, con tres cosas:
  1. **recuperación de lock-on**: sin lock ~`T_LOST=120` cuadros -> vuelve a buscar (el script `com_think.bin`
     reinicia `CA_SEARCH` cada medio segundo y nunca encuentra a un rival lejano: la CPU "se queda quieta");
  2. **reactivo**: si le pega un rival que no es su objetivo -> apunta al que le pega. Como el motor no guarda
     "último atacante", usa "un rival cuyo objetivo soy yo"; si mi objetivo actual también me apunta, no cambia;
  3. **estancado**: `T_STALE=360` cuadros sin que la CPU y su objetivo se peguen -> el rival vivo más cercano (3D).
  `COOLDOWN=180` entre cambios. Nunca a un aliado ni a un muerto; nunca toca el objetivo de un humano; Duelo
  (2 actores) vanilla. Si la pelea de la ISO corre a 60 o 30 cps no quedó verificado (nota de PENDING).
- **Parche 184**: nodos reales del árbol (`OURTAC`) para asistir choques y revivir: patrón reutilizable (bits de
  condición calculados por el port + nodos de datos interpretados por el evaluador real).
- **Por la regla "estado final real de la JP", el port debería tener como mínimo el equivalente del parche 120;
  hoy no lo tiene** [VERIFICADO: no hay nada equivalente en port/src ni src/battle].

### 1.4 Qué ve la IA según el estado del objetivo

| Estado del objetivo | Qué pasa hoy en el port | Marca |
|---|---|---|
| KO (muerto) | GetOpponent salta al otro rival vivo; vuelve si lo reviven | VERIFICADO (código) |
| Absorbido por fusión (vida 0, oculto 0xEB) | `IsDead` -> el otro rival (el fusionado). p100 corrigió las lecturas de cond/mgr/seq; las de act no | VERIFICADO (traza p100) / INFERIDO para act |
| Caído (derribado, no KO) | sigue siendo el objetivo; la IA usa su clase de estado (sense) — pero en act lee `objId ^ 1` | VERIFICADO (código) |
| Oculto / vanish / teletransporte | sigue siendo el objetivo; la visión (`UpdateSightPair`) decide | INFERIDO |
| En cinemática ajena (pre-cinemática congela a todos) | todos congelados; ningún cambio posible | INFERIDO (p77) |
| En choque / asistencia | SetPair / StartAssist fijan el objetivo; SeqMask bloquea cambios | VERIFICADO |
| Revive en curso (burla) | el que revive sigue siendo objetivo de su rival; el caído es "muerto" hasta levantarse | VERIFICADO (código p94) |
| Fusión en curso (pedido / danza) | los rivales siguen con su objetivo; la danza es pantalla completa | INFERIDO |

**IA atacando a un caído** [INFERIDO]: la IA original ya trata "rival caído/ocupado" (bit 0x10000 = clase 6 o
aturdido): espera o persigue. En 2v2 el problema es que, mientras su objetivo está en el suelo, la CPU no pasa al
otro rival que está pegándole a su compañero; y con las lecturas de act cruzadas puede creer "caído" a un
luchador que no lo está, o viceversa.

---

## 2. Nodos / condiciones / acciones de objetivo en el árbol

- **No hay ninguno** (sección 1.2). Agregar uno de verdad requiere: (a) una condición nueva (id libre ->
  `D_002EDA70` -> función nueva en la tabla) y (b) reglas nuevas en los datos de IA de CADA personaje (o en la
  lista común), como hizo la ISO 184 con su tabla propia.
- **Recomendación: NO tocar el árbol para el objetivo.** Hacer una **pasada propia del port** antes de
  `UpdateSightPair` (igual que la cueva de la ISO 120, que también está fuera del árbol), que solo escribe
  `sTarget[i]`. El árbol sigue igual y "ve" el nuevo objetivo por AI_OPP en ese mismo cuadro.
- **tagteam=0 / SYNCTEST** [INFERIDO, con la experiencia de p94-p100]: la pasada vive bajo `#ifdef PORT` y
  `Bt3TagTeam_Enabled() && FighterCount > 2`; con Tag Team apagado ni se llama ni tira dados -> byte-idéntico.
  Su estado (enfriamientos, contadores, acumuladores de daño) son estáticos de `bt3_tagteam.c` = estado de juego
  PORT_STATE (entran en savestate/rollback como los demás). Azar solo con el generador de la simulación (el que usa
  `Rand_Range` del árbol), nunca `rand()` del host ni reloj. SYNCTEST p54sync_on / p43sync_off debe seguir en 0.
  Ojo: tirar dados en Tag Team desplaza las tiradas posteriores del árbol: cambia el comportamiento (aceptable,
  es el objetivo) pero no la determinación.

---

## 3. Reglas propuestas

### 3.1 Candidatas evaluadas

| # | Regla | Datos necesarios | Costo | Comentario |
|---|---|---|---|---|
| A | Objetivo KO / absorbido / ausente -> el otro rival vivo | ya está (GetOpponent) | 0 | hacerlo explícito (escribir + traza) y decidir si se vuelve al revivido |
| B | El rival que más me pega (reactivo) | quién me golpeó (hook en el golpe) | bajo | ISO 120 (2). Mejor que el proxy de la ISO: el port puede registrar el atacante real en `btl_char_hit.c` |
| C | Rival con menos vida (rematar) | vida de ambos | bajo | solo bajo umbral (p. ej. <25 %) y cerca; si no, la CPU cruza el mapa |
| D | Rival vulnerable (aturdido, cargando ki, recuperándose de técnica, de espaldas) | estado del rival (ya en sense) | medio | ventanas cortas: riesgo de oscilar |
| E | El rival que ataca a mi compañero | objetivo de los rivales + golpes al compañero | bajo | "ayudar" |
| F | Compañero pide revive / fusión | estado BtlRevive / BtlFuse | bajo | más bien: proteger al que revive (el rival que lo ataca) |
| G | Repartirse: mi compañero ya pelea con mi objetivo y el otro rival está libre | objetivos de los 4 | bajo | evita 2-contra-1 permanente |
| H | No cambiar en combo, rush, choque, ulti, cinemática, guerra, asistencia, fusión | los bloqueos de CycleTarget + combo | 0 | obligatorio |
| I | Enfriamiento / histéresis | contador por luchador | 0 | obligatorio (ISO 180) |
| J | Azar por personalidad y nivel | `cpuLevel`, `aiType` | bajo | probabilidad de aplicar B-G, no de A/H |
| K | Estancado: N s sin contacto -> rival vivo más cercano | contador de contacto | bajo | ISO 120 (3) |
| L | Recuperación de lock-on | bit LockOnDisabled de sense | medio | ISO 120 (1); primero medir si pasa en el port |
| M | 1v2 / 2v1 y rival fusionado | conteo de vivos | 0 | con un solo rival vivo no hay elección: la pasada no hace nada |

### 3.2 Conjunto recomendado (orden de evaluación por CPU y por cuadro)

**Requisito previo (p102):** pasar las 19 lecturas `side ^ 1` de `btl_ai_act.c` por AI_OPP (y el controlador del
rival por el índice de luchador de ese objeto). Sin esto, cambiar de objetivo es medio cambio.

**v1 mínima = paridad con la ISO 120 + bloqueos** (lo que el usuario ya aprobó en la ISO):
0. **Elegible**: Tag Team, CPU con IA (inyectada, no `NoAi`), no humano, >= 2 rivales vivos y no absorbidos.
1. **Bloqueos (H)**: misma condición que CycleTarget (`SeqMask`, `InOwnSequence`, `sTechLock`, `sWarHold`) + mi
   asistencia activa + fusión de mi equipo en ASKING/CHANGING + revive en curso (mío) + escena en pantalla única
   (cinemática / danza / transformación) + mi acción es un ataque encadenado (combo). Si bloquea: no se cambia y el
   enfriamiento no corre.
2. **A explícita**: objetivo KO/absorbido/ausente -> otro rival vivo (escribe `sTarget`, sin enfriamiento).
3. **B reactiva**: me golpeó (daño real, registrado en el golpe) un rival que no es mi objetivo, y mi objetivo
   actual NO me tiene como objetivo -> el atacante. Con enfriamiento.
4. **K estancada**: 6 s (180 cuadros del port; la ISO usaba 360 sin saber si eran 60 o 30 cps) sin que yo y mi
   objetivo nos peguemos -> rival vivo más cercano (si es otro). Con enfriamiento.
5. **I enfriamiento**: 6 s (180 cuadros) entre cambios por B/K por luchador; A no lo consume ni lo respeta.

**v2 (después de que el usuario juegue v1):**
6. **E/F ayudar**: si mi compañero está por debajo de 35 % (o reviviendo / pidiendo fusión) y un rival lo está
   golpeando, ese rival (probabilidad por nivel).
7. **G repartirse**: si mi compañero y yo apuntamos al mismo rival, el otro rival está libre (no apunta a ninguno
   de nosotros en combate) y está más cerca de mí -> ese (prob. por personalidad).
8. **C rematar**: rival por debajo de 20 % y a < X unidades -> ese.
9. **J azar**: cada regla 6-8 se aplica con probabilidad = f(`cpuLevel`) (p. ej. 30 % en nivel bajo, 90 % alto),
   tirada del generador de simulación UNA vez por evaluación (no por cuadro) para no gastar dados.
10. **L lock-on** si las mediciones lo muestran.

**D (vulnerable)** queda fuera: ventanas de pocos cuadros -> oscilación; la IA original ya castiga dentro de su
objetivo.

**Rival fusionado / 1v2 / 2v1 (M)**: con un solo rival vivo (fusionado, o el otro KO) la pasada no hace nada:
todos van al que queda (A). El que está solo contra dos no tiene elección; los dos contra uno tampoco.

### 3.3 Por qué este orden
A es corrección (nunca pelear contra la nada); H evita romper lo que el usuario ya probó (secuencias, choques,
asistencia, fusión); B y K son exactamente lo que la ISO ya hacía y el usuario aprobó; el resto es "carácter" y
necesita ajuste en vivo.

---

## 4. Interacciones

- **Revive (p94)**: hoy el revivido vuelve a ser objetivo de quien lo tenía (sTarget sin borrar). Con A explícita
  se reescribe y NO vuelve (como la ISO 99). Pregunta al usuario (Q3). El que revive no puede ser cambiado de
  objetivo durante la burla (bloqueo). v2: un rival que le pega al que revive es candidato de "ayudar" (E).
- **Fusión**: el absorbido nunca es candidato (vida 0 = `IsDead`); durante ASKING/CHANGING la pareja que se fusiona
  no cambia; los rivales sí podrían, pero la danza es pantalla única (bloqueo de escena). Tras la defusión el
  absorbido vuelve a ser candidato.
- **Choque / asistencia**: `SetPair` y `StartAssist` mandan; SeqMask bloquea. La CPU que asiste (p83/p184 ISO)
  apunta al enemigo del choque por StartAssist; al terminar, su objetivo queda ese enemigo (no se restaura el
  anterior) [VERIFICADO código].
- **Cámara de cuadrante / HUD**: la cámara de un humano sigue a SU objetivo; el cambio de la CPU no mueve ninguna
  cámara humana. Los cuadrantes de CPU (espectador / CPU visible) y el panel del rival del HUD (`hud_a.c:422`)
  siguen al objetivo de su luchador: un cambio de la CPU cambia el panel del rival de su vista y gira su cámara
  [INFERIDO: no capturado]. Con enfriamiento de 6 s no debería parpadear. No existe hoy un indicador de objetivo
  sobre los personajes [VERIFICADO: no hay código de marcador] (Q5).
- **Determinismo / rollback**: estado en estáticos PORT_STATE de bt3_tagteam.c; azar solo del generador de
  simulación; la pasada corre en el mismo punto del cuadro para todos (BtlAiMgr_Update, en orden de luchador).
  Online: la CPU solo existe local hoy; si en el futuro hay CPU online, el mismo código es determinista.

---

## 5. Pruebas

**Trazas (testing, solo stdout, nada de punteros del host en código de juego — lección del crash ptr32 de p100):**
- `BT3_TRACE_AITARGET=1`: una línea por cambio:
  `bt3: aitarget: fighter F X -> Y (reason DEAD|ABSORBED|HIT_BY|STALE|HELP|SPREAD|FINISH) frame N` y por rechazo
  con motivo (`LOCK seq|tech|war|assist|fuse|revive|scene|combo`, `COOLDOWN k`).
- Contador al final de la pelea: cambios por minuto por luchador, oscilaciones (X->Y->X en < 10 s), cuadros sin
  objetivo válido (GetOpponent devuelve muerto), cuadros con objetivo != AI_OPP de act (debe ser 0 tras p102).
- Para L (lock-on): traza del bit de situación "sin lock" por CPU y su duración.

**Escenarios `match_tests` (headless con pc72.sh + ventana con win97cap.ps1):**
1. 2 CPU vs 2 CPU, IA encendida, 3 min: métricas base (antes / después).
2. Humano quieto (noai) 0 apuntando a 1, rival 3 CPU apuntando a 2: 0 golpea a 3 -> 3 debe cambiar a 0 (B).
3. KO del objetivo con `BT3_TEST_KILL<f>` -> A en el mismo cuadro; luego revive (`BT3_TEST_REVIVE_CPU`) -> Q3.
4. Objetivo inalcanzable (rival `noai` lejos, `BT3_TEST_NEAR_*`) -> K a los 6 s.
5. Durante choque asistido, rush, ulti con cinemática, fusión (danza), revive -> 0 cambios (bloqueos).
6. Tag Team off y 1v1: byte-idéntico (SYNCTEST p54sync_on / p43sync_off 0 diferencias, y los mismos logs de IA
   que antes en 1v1).

**Lo que solo el usuario puede juzgar:** la "sensación" (si la CPU parece inteligente o nerviosa), los tiempos
(6 s / 6 s), cuánto ayuda al compañero, si es justo que dos CPU se repartan o se junten contra un humano.

---

## 6. Estimación y riesgos

| Parte | Contenido | Verificable por traza |
|---|---|---|
| p102 | Prerrequisito: 19 lecturas de `btl_ai_act.c` por AI_OPP (+ índice del controlador rival); traza `BT3_TRACE_AITARGET` y métricas (sin reglas) | sí |
| p103 | v1: pasada del port con 0-5 (A explícita, bloqueos, B con registro del atacante real, K, enfriamiento); escenarios 2-6 | sí |
| p104 | ajuste tras prueba del usuario (tiempos, Q1-Q5) | parcialmente |
| p105 | v2: E/F ayudar, G repartirse, C rematar, J azar por nivel/personalidad | parcialmente |
| p106 | (si hace falta) L recuperación de lock-on, o nodos reales en el árbol (patrón ISO 184) | sí |

**Riesgos:**
- Oscilación entre dos rivales (mitigado por enfriamiento + histéresis "mi objetivo también me apunta").
- Cambiar de objetivo a mitad de un combo -> golpes al aire / cámara de su vista girando (bloqueo de combo:
  detectar bien "ataque encadenado" puede requerir mirar la acción actual; riesgo de falsos negativos).
- Dos CPU que siempre se juntan contra el humano (o nunca) -> sensación injusta; es decisión del usuario (Q2).
- Desplazar tiradas del generador cambia el comportamiento de partidas grabadas viejas en Tag Team
  (las grabaciones de TAS de Tag Team hechas antes de p103 dejarían de reproducirse igual) [INFERIDO].
- p102 cambia lo que la IA percibe en 4 luchadores: puede cambiar comportamientos ya probados por el usuario
  (para bien, pero hay que re-probar asistencia/revive de la CPU).

---

## 7. Preguntas para el usuario

- **Q1** v1 = paridad con la ISO 120 (reactivo + estancado + enfriamiento 6 s, nunca humanos) ¿OK, o quiere desde ya
  "ayudar al compañero" (E/F)?
- **Q2** ¿Las dos CPU rivales pueden juntarse contra un mismo humano (2 contra 1) o deben preferir repartirse (G)?
  ¿Depende del nivel de dificultad?
- **Q3** Cuando un luchador es revivido, ¿sus rivales vuelven a él (hoy, port) o siguen con el que tenían (ISO 99)?
- **Q4** Agresividad por nivel: ¿la CPU de nivel bajo cambia menos (más "tonta") o igual?
- **Q5** ¿Quiere un indicador visible del objetivo de cada CPU (sobre el personaje o en el HUD) para entender qué
  hace? (Hoy no hay ninguno.)
- **Q6** Tiempos iniciales: estancado 6 s, enfriamiento 6 s (la ISO: 360/180 cuadros sin confirmar 30 o 60 cps).

---

## 8. Decisiones del usuario (2026-11-15) e implementación (partes 102 y 103)

**Respuestas:** Q1 v1 = ISO 120 con los bloqueos propuestos; Q2 las 2 CPU rivales PUEDEN juntarse contra un mismo humano
(no hay regla de "repartirse"); Q3 al revivir a alguien sus rivales NO vuelven a él (siguen con quien tenían, como la
ISO 99); Q4 sin nivel de IA que cambie la frecuencia; Q5 sin indicador visible (solo la traza `BT3_TRACE_AITARGET`);
Q6 6 s de estancado y 6 s de enfriamiento, constantes ajustables.

**60 o 30 cps (Q6) [VERIFICADO]:** el bucle de batalla corre a **30 cuadros por segundo**: el reloj de la pelea
(`btl_seq.c` `BtlClock_Tick`, llamado una vez por cuadro de batalla por `BtlSeq_TickClocks`) suma 34 + 32 + 34 ms cada
tres cuadros (100 ms / 3). `ComManager::step` (= `BtlAiMgr_Update`, donde se enganchaba la cueva del parche 120) corre
una vez por cuadro de batalla. Así que los valores de la ISO eran **360 = 12 s** de estancado y **180 = 6 s** de
enfriamiento. Port: 6 s = **180** cuadros para ambos (`BT3_AITGT_STALE`, `BT3_AITGT_COOLDOWN` en bt3_tagteam.c).

**Parte 102 (prerrequisito, sin cambio de reglas):**
- Las 19 lecturas `side ^ 1` de `btl_ai_act.c` pasan por `AI_OPP` (objeto del objetivo real) y el controlador del rival
  por `AI_OPP_IDX` (`BtlAi_PortOppIdx`: índice de luchador de ese objeto). "El rival está detrás de mí" (que el original
  preguntaba al controlador del rival, cuyo rival era `side ^ 1` = yo) pasa a ser un par explícito
  (`BtlAiSense_PortBehindPair(rival, yo)`, mismas operaciones; también en `btl_ai_seq.c` `BtlAiStep_ChargeKi`).
  Tag Team apagado: `side ^ 1` como el original.
- Arreglo menor: en `btl_ai_cond.c` y `btl_ai_mgr.c` el bloque `AI_OPP` de p100 estaba anidado dentro de `#ifdef PORT`
  (sin PORT no existía `AI_OPP`); ahora queda al mismo nivel que en `btl_ai_seq.c`.
- [VERIFICADO por traza] en estas peleas los objetos de los luchadores 0-3 son 0-3 (el lado de la IA = índice = objeto).
- Traza `BT3_TRACE_AITARGET=1` (solo stdout): cada cambio del objetivo que sigue una CPU con su motivo, y cada 1800
  cuadros por CPU: cambios (y por minuto), oscilaciones (vuelta al anterior en < 10 s), cuadros sin objetivo válido.

**Parte 103 (v1):** pasada propia del port antes de `UpdateSightPair` (`Bt3TagTeam_AiRetarget`), solo escribe `sTarget`,
el árbol de IA intacto, sin azar (la ISO 120 tampoco tenía):
1. bloqueos: secuencia/asistencia (`SeqMask`), técnica/skill/rush/corte propio, `sTechLock`, guerra, asistiendo, fusión
   de su equipo pedida/danza/defusión (`BtlFuse_PortBusy`), revive propio, una vista a pantalla completa (cinemática,
   transformación, danza) y 1 s después de cada golpe que conecta (combo). Bloqueada no cuenta "sin contacto";
2. (todos los luchadores, humanos incluidos: `Bt3TagTeam_PinTargets` una vez por cuadro) objetivo KO/absorbido/ausente
   -> el enemigo de respaldo, y QUEDA escrito: el revivido no recupera a sus atacantes (Q3);
3. HIT_BY: le pegó un enemigo que no es su objetivo y su objetivo no lo tiene a él -> ese enemigo (golpe real, anotado
   en `BtlHit_ApplyHit`: `Bt3TagTeam_NoteHit`);
4. STALE: 180 cuadros sin golpe entre él y su objetivo (en cualquier sentido) -> el enemigo en pie más cercano;
5. 3 y 4 esperan 180 cuadros desde su último cambio por 3 o 4.
Solo CPU con IA encendida (el bucle de la IA ya salta `:noai` y ausentes) y >= 2 enemigos en pie (1v2, 2v1 con el
solitario sin elección, equipo fusionado: no hace nada salvo la regla 2).
