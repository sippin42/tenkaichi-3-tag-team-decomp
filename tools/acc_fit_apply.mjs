#!/usr/bin/env node
// (part accapply12) The final accessory fit of the game, from the owner's own fits (2026-12-02).
//
// The owner fitted every accessory on every character with the private fitting tool (branch accfit12, a build with
// BT3_ACCFIT_TOOLS; never in the game). What he saw there, and what this table makes the game draw, is, for each
// character and accessory:
//   1. the GENERAL BASE "general-1": the game's fit (port/src/bt3_accessory_fit.h kAccFit + the part's bone), with the
//      wrists (wrist_left / wrist_right) hung from the FOREARM (0x22 / 0x14) at the wrist joint's rest offset, and the
//      bow tie ("mono") always an exception of its own on the CHEST (0x11);
//   2. the LEARNED LAYER "learned-1" (it was on in all his exports): medians of his earlier fits, per part, in units of
//      the character's size, and the candy cane ("baston-navidad") as an exception;
//   3. his own changes per character: accfit_<id>_<Name>.json (format 3), type fits (a part) and exceptions (one
//      accessory), for every costume (-1) or one model variant (0..7).
// The values are computed with the tool's own arithmetic (single-precision floats, step by step, as its C++ does; the
// matrix in double, rounded to 1/65536 as the tool passed it to the drawing), so the game gets the same integers.
//
// Usage (node, from the repository's root; reads only, writes the header to stdout):
//   node tools/acc_fit_apply.mjs <exports folder> <gamedata/pzs3us1 folder> <accesorios_tienda_v1 folder> > port/src/bt3_accessory_table.h
//   node tools/acc_fit_apply.mjs ... --check     (compares every value with the numbers the tool itself wrote in the
//                                                 exports and in accfit_capa_aprendida.json; prints the differences)
import fs from 'node:fs';
import path from 'node:path';

const [exportsDir, modelDir, shopDir] = process.argv.slice(2);
const CHECK = process.argv.includes('--check');
if (!exportsDir || !modelDir || !shopDir) {
  console.error('usage: node tools/acc_fit_apply.mjs <exports> <gamedata/pzs3us1> <accesorios_tienda_v1> [--check]');
  process.exit(2);
}
const F = Math.fround;
const lround = x => (x < 0 ? -Math.floor(-x + 0.5) : Math.floor(x + 0.5)); // (C lround / lroundf: halves away from zero)
const CHARAS = 161;
const PARTS = ['head', 'face', 'neck', 'back', 'wrist_left', 'wrist_right', 'waist'];
const PART_NODE = [0x2F, 0x2F, 0x2E, 0x11, 0x23, 0x15, 0x03];
const BASE_ID = 'general-1 (2026-12-02: wrists on the forearms, bow tie on the chest)';
const LEARNED_ID = 'learned-1 (2026-12-02: medians of the owner\'s exports of 42 characters)';

// ---------------------------------------------------------------- the game's fit today (kAccFit)
const fitText = fs.readFileSync(new URL('../port/src/bt3_accessory_fit.h', import.meta.url), 'utf8');
const kAccFit = [];
for (const line of fitText.split('\n')) {
  const m = line.match(/^\s*\{\{(.*)\}\},\s*\/\*\s*(\d+)/);
  if (!m) continue;
  const rows = m[1].split('}, {').map(r => r.replace(/[{}]/g, '').split(',').map(x => parseInt(x, 10)));
  kAccFit[+m[2]] = rows;
}
if (kAccFit.length !== CHARAS) throw new Error('kAccFit: ' + kAccFit.length + ' rows');

function gameFit(part, c) { // (the tool's game_fit: int / 1000.0f)
  const f = kAccFit[c][part];
  return { node: PART_NODE[part], pos: [F(f[1] / 1000), F(f[2] / 1000), F(f[3] / 1000)], rot: [0, 0, 0], scale: F(f[0] / 1000) };
}

// ---------------------------------------------------------------- the skeletons (costume 0's model, joints at rest)
const skel = [];
for (let c = 0; c < CHARAS; c++) {
  const f = fs.readFileSync(path.join(modelDir, String(1423 + 10 * c).padStart(5, '0') + '.bin'));
  const u32 = o => f.readUInt32LE(o);
  const m = u32(12) & ~3;
  let o = m + u32(m + 0x6C);
  const org = {};
  for (let guard = 0; guard < 512; guard++) {
    const nxt = f.readInt32LE(o), last = f.readUInt16LE(o + 6), node = f.readUInt16LE(o + 10);
    if (node < 0x80) org[node] = [0, 1, 2].map(i => f.readFloatLE(o + 0x10 + 4 * i));
    if (last || nxt <= 0) break;
    o += nxt;
  }
  skel[c] = org;
}

// ---------------------------------------------------------------- 1. the general base
function generalFit(part, c) {
  const r = gameFit(part, c);
  if (part === 4 || part === 5) {
    const wrist = part === 4 ? 0x23 : 0x15, fore = part === 4 ? 0x22 : 0x14, s = skel[c];
    if (s[wrist] && s[fore] && r.node === wrist) {
      for (let k = 0; k < 3; k++) r.pos[k] = F(r.pos[k] + F(s[wrist][k] - s[fore][k]));
      r.node = fore;
    }
  }
  return r;
}
const MONO_E0 = [F(0), F(F(-0.830) + F(2.134592)), F(F(0.940) - F(0.569163))];
function generalException(slug, c) {
  if (slug !== 'mono') return null;
  const s = skel[c];
  if (!s[0x11] || !s[0x2E]) return null;
  const k = gameFit(2, c).scale;
  return { node: 0x11, pos: [0, 1, 2].map(i => F(F(s[0x2E][i] - s[0x11][i]) + F(k * MONO_E0[i]))), rot: [F(-57), 0, 0], scale: k };
}

// ---------------------------------------------------------------- 2. the learned layer (on in all the owner's exports)
const LEARNED = [
  [1, 0.875, [0, -0.253, -0.147], [21, 0, 0]],
  [3, 1.0, [0, -0.750, -0.689], [-15.8, 0, 0]],
  [2, 1.103, [0, -0.483, 0], [0, 0, 0]],
  [0, 1.017, [0, 0, 0.242], [0, 0, 0]],
  [6, 1.0, [0, 0.206, 0.267], [0, 0, 0]],
  [4, 0.89, [0, 0, 0], [0, 0, 0]],
  [5, 0.89, [0, 0, 0], [0, 0, 0]],
].map(([p, s, d, r]) => ({ part: p, scale: F(s), d: d.map(F), rot: r.map(F) }));
function baseFit(part, c) {
  const f = generalFit(part, c), g = gameFit(part, c).scale;
  for (const r of LEARNED) {
    if (r.part !== part) continue;
    f.scale = F(f.scale * r.scale);
    for (let i = 0; i < 3; i++) {
      f.pos[i] = F(f.pos[i] + F(g * r.d[i]));
      f.rot[i] = F(f.rot[i] + r.rot[i]);
    }
  }
  return f;
}
function baseException(slug, c) {
  const e = generalException(slug, c);
  if (e) return e;
  if (slug === 'baston-navidad') {
    const f = gameFit(3, c), g = f.scale, d = [0, -0.181, -0.503].map(F), rot = [-12.4, 0, -21.2].map(F);
    for (let i = 0; i < 3; i++) {
      f.pos[i] = F(f.pos[i] + F(g * d[i]));
      f.rot[i] = rot[i];
    }
    return f;
  }
  return null;
}

// ---------------------------------------------------------------- 3. the owner's exports (format 3)
const files = fs.readdirSync(exportsDir).filter(f => /^accfit_\d{3}_.*\.json$/.test(f)).sort();
const own = []; // { kind, part, slug, chara, costume, fit, tool: {m, posMilli, scaleMilli} }
for (const f of files) {
  const text = fs.readFileSync(path.join(exportsDir, f), 'utf8');
  const lines = text.split('\n');
  const head = lines[0];
  if (!head.includes('"format_version": 3')) throw new Error(f + ': not format 3');
  if (!head.includes(BASE_ID + ' + ' + LEARNED_ID)) throw new Error(f + ': not made on ' + BASE_ID + ' + ' + LEARNED_ID);
  for (const l of lines) {
    if (!l.includes('"kind"')) continue;
    const e = JSON.parse(l.trim().replace(/,$/, ''));
    own.push({
      kind: e.kind, part: PARTS.indexOf(e.part), slug: e.kind === 'type' ? null : e.accessory_slug, chara: e.character_id, costume: e.costume,
      fit: { node: e.bone, pos: e.position.map(F), rot: e.rotation_deg.map(F), scale: F(e.scale),
        // (what the tool drew, exactly: its own integers, and its matrix (printed to 6 decimals) rounded to 1/65536; the
        // position / rotation / scale fields are rounded for reading and may hold less than the tool had in hand)
        exact: { m: e.matrix_rows.flat().map(v => lround(v * 65536)), d: e.position_milli, scale: e.scale_milli } },
      tool: { m: e.matrix_rows.flat(), posMilli: e.position_milli, scaleMilli: e.scale_milli, file: f },
    });
  }
}

// ---------------------------------------------------------------- the shop's pieces: slug -> the name inside the file
const pieces = {};
for (const f of fs.readdirSync(shopDir).filter(f => f.endsWith('.bt3acc'))) {
  const b = fs.readFileSync(path.join(shopDir, f));
  let n = b.subarray(0x50, 0x70);
  n = n.subarray(0, n.indexOf(0) >= 0 ? n.indexOf(0) : 32);
  pieces[f.replace(/\.bt3acc$/, '')] = { name: n, part: b.readUInt32LE(0x10) };
}

// ---------------------------------------------------------------- what the tool gave the drawing (AccFitTool_Query)
const K = Math.PI / 180;
function fitMatrix(f) { // the tool's fit_matrix: double, M = scale x Rx x Ry x Rz (row vectors)
  const a = f.rot[0] * K, b = f.rot[1] * K, g = f.rot[2] * K;
  const rx = [[1, 0, 0], [0, Math.cos(a), Math.sin(a)], [0, -Math.sin(a), Math.cos(a)]];
  const ry = [[Math.cos(b), 0, -Math.sin(b)], [0, 1, 0], [Math.sin(b), 0, Math.cos(b)]];
  const rz = [[Math.cos(g), Math.sin(g), 0], [-Math.sin(g), Math.cos(g), 0], [0, 0, 1]];
  const t = [0, 1, 2].map(i => [0, 1, 2].map(j => { let s = 0; for (let n = 0; n < 3; n++) s += rx[i][n] * ry[n][j]; return s; }));
  return [0, 1, 2].flatMap(i => [0, 1, 2].map(j => { let s = 0; for (let n = 0; n < 3; n++) s += t[i][n] * rz[n][j]; return s * f.scale; }));
}
function drawn(f) {
  if (f.exact) return { node: f.node, m: f.exact.m, scale: f.exact.scale, d: f.exact.d };
  return { node: f.node, m: fitMatrix(f).map(v => lround(v * 65536)), scale: lround(F(f.scale * F(1000))), d: f.pos.map(p => lround(F(p * F(1000)))) };
}

// ---------------------------------------------------------------- the final table
const typeAll = []; // [c][part]
for (let c = 0; c < CHARAS; c++) typeAll[c] = PARTS.map((_, p) => ({ fit: baseFit(p, c), src: 'base' }));
const typeCos = [], excs = [];
for (const o of own) {
  if (o.kind === 'type' && o.costume < 0) typeAll[o.chara][o.part] = { fit: o.fit, src: o.tool.file };
  else if (o.kind === 'type') typeCos.push(o);
}
const excKey = (slug, c, cos) => slug + '@' + c + '@' + cos;
const excMap = new Map();
for (let c = 0; c < CHARAS; c++) {
  for (const slug of ['mono', 'baston-navidad']) {
    const b = baseException(slug, c);
    if (b) excMap.set(excKey(slug, c, -1), { slug, chara: c, costume: -1, part: pieces[slug].part, fit: b, src: 'base' });
  }
}
for (const o of own) if (o.kind === 'exception') excMap.set(excKey(o.slug, o.chara, o.costume), { slug: o.slug, chara: o.chara, costume: o.costume, part: o.part, fit: o.fit, src: o.tool.file });
for (const v of excMap.values()) excs.push(v);
excs.sort((a, b) => a.chara - b.chara || (a.slug < b.slug ? -1 : a.slug > b.slug ? 1 : 0) || a.costume - b.costume);
typeCos.sort((a, b) => a.chara - b.chara || a.part - b.part || a.costume - b.costume);
for (const e of excs) if (!pieces[e.slug]) throw new Error('no piece for exception ' + e.slug);

// ---------------------------------------------------------------- --check: against the tool's own numbers
if (CHECK) {
  const learnedText = fs.readFileSync(path.join(exportsDir, 'accfit_capa_aprendida.json'), 'utf8');
  const baseText = fs.readFileSync(path.join(exportsDir, 'accfit_BASE_general.json'), 'utf8');
  const ref = [];
  for (const l of learnedText.split('\n').concat(baseText.split('\n'))) {
    if (!l.includes('"kind"')) continue;
    const e = JSON.parse(l.trim().replace(/,$/, ''));
    if (e.kind === 'base_type') continue; // (the base alone, without the learned layer: not what the owner saw)
    ref.push({ what: e.kind + ' ' + (e.accessory_slug || e.part) + ' chara ' + e.character_id, e,
      mine: e.kind === 'learned_type' ? baseFit(PARTS.indexOf(e.part), e.character_id) : baseException(e.accessory_slug, e.character_id) });
  }
  for (const o of own) ref.push({ what: o.kind + ' ' + (o.slug || PARTS[o.part]) + ' chara ' + o.chara + ' costume ' + o.costume, e: { bone: o.fit.node, matrix_rows: [o.tool.m.slice(0, 3), o.tool.m.slice(3, 6), o.tool.m.slice(6)], position_milli: o.tool.posMilli, scale_milli: o.tool.scaleMilli }, mine: o.fit });
  let maxM = 0, maxD = 0, maxS = 0, bad = 0;
  for (const r of ref) {
    const d = drawn(r.mine);
    const em = r.e.matrix_rows.flat(), ep = r.e.position_milli, es = r.e.scale_milli;
    const dm = Math.max(...d.m.map((v, i) => Math.abs(v / 65536 - em[i])));
    const dd = Math.max(...d.d.map((v, i) => Math.abs(v - ep[i])));
    const ds = Math.abs(d.scale - es);
    maxM = Math.max(maxM, dm); maxD = Math.max(maxD, dd); maxS = Math.max(maxS, ds);
    if (d.node !== r.e.bone || dm > 2e-5 || dd > 1 || ds > 1) {
      bad++;
      if (bad <= 20) console.log('DIFF', r.what, 'bone', d.node, r.e.bone, 'm', dm.toExponential(2), 'd', dd, 's', ds);
    }
  }
  console.log(`checked ${ref.length} fits against the tool's numbers: ${bad} beyond the print precision; max matrix difference ${maxM.toExponential(2)} (the tool printed 6 decimals), max position difference ${maxD} thousandths, max scale difference ${maxS} thousandths`);
  console.log(`table: ${CHARAS} x 7 type fits (${own.filter(o => o.kind === 'type' && o.costume < 0).length} from the exports), ${typeCos.length} per-costume type fits, ${excs.length} exceptions (${excs.filter(e => e.src !== 'base').length} from the exports)`);
  process.exit(bad ? 1 : 0);
}

// ---------------------------------------------------------------- the header
const cstr = b => '"' + [...b].map(x => (x >= 0x20 && x < 0x7F && x !== 0x22 && x !== 0x5C ? String.fromCharCode(x) : '\\' + x.toString(8).padStart(3, '0'))).join('') + '"';
const row = f => { const d = drawn(f); return `{0x${d.node.toString(16).toUpperCase().padStart(2, '0')}, ${d.scale}, {${d.d.join(', ')}}, {${d.m.join(', ')}}}`; };
const out = [];
out.push('/* Generated by tools/acc_fit_apply.mjs from the owner\'s accessory fits (2026-12-02): DO NOT EDIT.');
out.push('   (part accapply12) What the game draws for each character, part and accessory: the general base "' + BASE_ID + '" +');
out.push('   the learned layer "' + LEARNED_ID + '" + the owner\'s ' + files.length + ' per-character');
out.push('   files (tagteam_pc_port/accfit_exports_dueno_final_20261202). Each fit = { bone, scale (thousandths), offset in the');
out.push('   bone\'s own axes (thousandths of game units), matrix M = scale x Rx x Ry x Rz (row vectors, 1/65536) }: v\' = v x M + d,');
out.push('   then the bone\'s world matrix (Port_AccQueueMesh). Order (port/src/bt3_accessory.c acc_fit_for): the accessory\'s');
out.push('   exception for that model variant, then for every variant, then the part\'s fit for that variant, then kAccTypeFit. */');
out.push('typedef struct AccFinal {');
out.push('    unsigned char node;');
out.push('    int scale, d[3], m[9];');
out.push('} AccFinal;');
out.push('');
out.push('static const AccFinal kAccTypeFit[' + CHARAS + '][7] = {');
for (let c = 0; c < CHARAS; c++) out.push('    {' + typeAll[c].map(t => row(t.fit)).join(', ') + '}, /* ' + c + ' */');
out.push('};');
out.push('');
out.push('/* a part\'s fit for one model variant only (0..3 costumes 1..4, 4..7 the same battle-damaged) */');
out.push('typedef struct AccFinalCos {');
out.push('    unsigned char chara, variant, part;');
out.push('    AccFinal fit;');
out.push('} AccFinalCos;');
out.push('static const AccFinalCos kAccTypeCos[] = {');
for (const t of typeCos) out.push(`    {${t.chara}, ${t.costume}, ${t.part}, ${row(t.fit)}}, /* ${PARTS[t.part]} */`);
out.push('    {255, 0, 0, {0}},');
out.push('};');
out.push('');
out.push('/* one accessory\'s own fit on a character (variant -1 = every one), by the name inside the .bt3acc (+0x50), sorted by');
out.push('   character: kAccExcFirst[c] .. kAccExcFirst[c + 1] - 1 are character c\'s */');
out.push('typedef struct AccFinalExc {');
out.push('    unsigned char chara;');
out.push('    signed char variant;');
out.push('    const char *name;');
out.push('    AccFinal fit;');
out.push('} AccFinalExc;');
out.push('static const AccFinalExc kAccExc[] = {');
for (const e of excs) out.push(`    {${e.chara}, ${e.costume}, ${cstr(pieces[e.slug].name)}, ${row(e.fit)}}, /* ${e.slug} */`);
out.push('};');
const first = [];
let i = 0;
for (let c = 0; c <= CHARAS; c++) {
  while (i < excs.length && excs[i].chara < c) i++;
  first.push(i);
}
out.push('static const unsigned short kAccExcFirst[' + (CHARAS + 1) + '] = {' + first.join(', ') + '};');
out.push('');
process.stdout.write(out.join('\n'));
