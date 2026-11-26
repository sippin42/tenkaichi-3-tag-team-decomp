# Accessory pieces for BT3 Tag Team: modder guide

> To make a piece, the LEEME.txt of the "Accesorios BT3" package and its COMPROBAR.bat are enough (part 296: the .json
> is written for you and no Python install is needed). This guide is the technical detail. In the package,
> `template_<part>.glb` is `PLANTILLA_<folder>_EN.glb`, and `PLANTILLA_<folder>_ES.glb` is the same one with all its
> texts in Spanish (`template_<part>_es.glb`, part 296b).

An accessory is a small rigid object (a hat, glasses, a collar, a cape-like plate, a bracelet, a belt...) that the game
draws on one part of ANY character and that follows that part when the character moves. You make it in Blender (or any
program that exports glTF 2.0), we convert it to the game's own format with `acc_convert.py`.

## 1. What you deliver: three files

| File | What |
|---|---|
| `my_piece.glb` | the 3D piece, glTF 2.0 binary (Blender: File > Export > glTF 2.0) |
| `my_piece.png` | its texture (one picture) |
| `my_piece.json` | a short text file: which part of the body it goes on |

`my_piece.json` (copy the `sample_<part>.json` of the part you chose and edit it):

```json
{
  "version": 1,
  "name": "Straw hat",
  "author": "your name",
  "part": "head",
  "model": "my_piece.glb",
  "texture": "my_piece.png"
}
```

`part` is one of: `head`, `face` (glasses, masks), `neck`, `back`, `wrist_left`, `wrist_right`, `waist`.
`wrist_left` is the CHARACTER's left wrist (on your right when the character looks at you).

## 2. The template

| File | Use |
|---|---|
| `template_<part>.glb` (7 files) | **start here.** A generic mannequin placed so that the part's ANCHOR POINT is at the origin, the part's ZONE drawn as a coloured see-through box, the anchor (yellow ball) and its axes (red +X, green +Y, blue +Z), a ruler in centimetres, the limits written in the scene |
| `mannequin_reference.glb` | the whole mannequin standing on the ground with all 7 zones and anchors, a ruler in metres: to see where each part is |
| `sample_<part>.json` | the JSON of section 1 for each part |

Open a template in Blender: **File > Import > glTF 2.0 (.glb/.gltf)**. Every object has a name that says what it is
(`ZONE head - max 0.50 x 0.60 x 0.50 m`, `ANCHOR head (node 0x2F) = origin of a head piece`, `AXIS +Z = FRONT ...`,
`RULER ...`, `LIMITS ...`). The zones are semi-transparent: use the viewport shading **Material Preview** to see through
them. The numbers of each zone are also in the object's Custom Properties (Object properties > Custom Properties).

The mannequin is a generic body made of simple shapes on the reference skeleton's joint positions. It is NOT a model of
the game. It has the proportions of the game's reference body (Goku (Early): 1.93 m to the top of the hair).

## 3. The rules

- **Origin = anchor point.** The point (0, 0, 0) of your file is the part's anchor point (the joint of the bone the piece
  hangs on). In `template_<part>.glb` the anchor is already at the origin: model your piece where it must sit on the
  mannequin and do NOT move it afterwards.
- **Axes** (Blender's glTF export with "+Y Up", the default): in the exported file +Y is up, +Z is the front (where the
  character looks), +X is the character's left. In Blender itself that means: Z up, the character looks toward Blender's
  −Y (the Front view, numpad 1, shows its face), +X is its left. Nothing to change: just keep "+Y Up" ticked.
- **Units**: metres (Blender's default unit scale 1.0). 1 m = 10 game units.
- **Pose**: the mannequin is in a T pose: arms along X, palms down, thumbs to the front. A bracelet goes around the forearm
  along X. The piece then follows the bone in every animation.
- **Size**: stay INSIDE the coloured zone of your part. The zone is the most room a piece of that part has:

| Part | Anchor (bone) | Anchor on the mannequin (X, Y, Z) m | Zone around the anchor: X / Y / Z (m) | Max size (m) | For |
|---|---|---|---|---|---|
| head | head 0x2F | 0, 1.625, 0.014 | −0.25..0.25 / −0.05..0.55 / −0.25..0.25 | 0.50 x 0.60 x 0.50 | hats, helmets, horns, halos |
| face | head 0x2F | 0, 1.625, 0.014 | −0.20..0.20 / −0.12..0.20 / 0.00..0.30 | 0.40 x 0.32 x 0.30 | glasses, masks, visors |
| neck | neck 0x2E | 0, 1.528, −0.013 | −0.16..0.16 / −0.12..0.10 / −0.16..0.20 | 0.32 x 0.22 x 0.36 | collars, scarves, necklaces |
| back | chest 0x11 | 0, 1.314, 0.044 | −0.30..0.30 / −0.45..0.40 / −0.60..−0.10 | 0.60 x 0.85 x 0.50 | swords, staffs, backpacks, wings |
| wrist_left | left wrist 0x23 | 0.737, 1.454, −0.026 | −0.15..0.05 / −0.10..0.10 / −0.10..0.10 | 0.20 x 0.20 x 0.20 | bracelets, watches |
| wrist_right | right wrist 0x15 | −0.737, 1.454, −0.026 | −0.05..0.15 / −0.10..0.10 / −0.10..0.10 | 0.20 x 0.20 x 0.20 | bracelets, watches |
| waist | waist 0x03 | 0, 1.009, 0.061 | −0.30..0.30 / −0.20..0.30 / −0.25..0.25 | 0.60 x 0.50 x 0.50 | belts, sashes, pouches |

  Useful numbers (around the head's anchor): top of the head +0.198 m, top of the hair +0.309 m, head half-width 0.166 m,
  the face (from the reference body's own mesh, measured): EYES level with the anchor (0.00 to +0.01 m; the template's
  black EYES line), mouth about −0.065 m, chin −0.115 m, hairline +0.085 m, face surface up to about +0.13 m in front.
  Glasses go at eye height, about 1.5 cm in front of the face. The back of the chest is about 0.21 m behind the back's anchor. The forearm runs from the elbow
  (0.237 m toward the body) to the wrist anchor; the hand goes about 0.17 m beyond it. The waist anchor is the hip
  joint, LOWER than the belt line: the reference body's sash is +0.12 to +0.19 m ABOVE the waist anchor (the template's
  black BELT line at +0.154 m), 0.17 m half-width, front +0.13 m, back −0.13 m; the trousers end at +0.116 m. A belt
  goes around that band, a little outside it.
- **Every character**: the game uses the same piece on all characters. The game fits it to each character (and to each
  form) by itself: it scales it and moves it from the mannequin's numbers to that character's head, face, neck, back,
  wrists or waist (a table made from the game's own models: small, big and giant characters included). You model ONE
  piece, on the mannequin; you do not make versions per character. Big hair goes through hats.

## 4. Limits (the converter refuses a piece over them)

- **600 strip vertices** after conversion (about 300 to 500 triangles: every vertex split by a UV seam or a sharp edge
  counts again, so fewer seams = more triangles) and a **32 KB** drawing chain.
- **One texture**, a PNG whose sides are powers of two from **8 to 256** pixels; **128 x 128 recommended** (bigger gives a
  warning). Any number of colours: it is reduced to **256 colours**. No transparency: the piece is opaque.
- **One material** (if your piece has several, all of them use the one PNG of the JSON: use one atlas texture).
- A **UV map** is needed. Normals are taken from the file (smooth or flat as you set them in Blender).
- No armature / bones, no animation, no shape keys (they are ignored). No Draco compression.

## 5. How to model, step by step

1. Import `template_<part>.glb` of your part (File > Import > glTF 2.0).
2. Add your mesh and model it around the origin, inside the coloured zone. Keep it light (see the limits).
3. UV-unwrap it and paint / assign ONE image texture (the PNG you will deliver).
4. Apply the object's scale and rotation (Object > Apply > All Transforms) so what you see is what is exported; do NOT
   move the origin of the scene.
5. Name the object as you like (for example `my_piece`); the name of the game piece is the `name` of the JSON.
6. Select ONLY your piece (not the mannequin, zones, labels...) and export (section 6).

## 6. Export from Blender (File > Export > glTF 2.0)

- Format: **glTF Binary (.glb)**.
- Include: **Limit to > Selected Objects** ticked (so the template objects are not exported).
- Transform: **+Y Up** ticked (the default).
- Data > Mesh: **Apply Modifiers** ticked, **UVs** ticked, **Normals** ticked; Tangents, Vertex Colors off.
- Data > Material: Export (or Placeholder; the texture comes from your PNG anyway).
- Data > Compression: **off**.
- Animation: **off** (untick Animation, Shape Keys, Skinning).
- Save as `my_piece.glb` next to `my_piece.png` and `my_piece.json`.

## 7. Check it yourself

You need Python 3 (no extra packages). `acc_convert.py` comes with this template (one folder up: `tools/acc_convert.py`; copy it next to your files or give its path). From the folder with your three files:

```
python acc_convert.py --check my_piece.json
```

It prints the limits with your numbers (OK / OVER THE LIMIT), the size of your piece, the box of its zone, whether it is
inside the zone (and by how much it sticks out and where if not) and which zones it falls in. The last line says
`RESULT: ACCEPTED`, `ACCEPTED, with warnings` or `NOT ACCEPTED`. Real output for the worked example `example/glasses.json` (round glasses for the face, made on `template_face.glb`):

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

If "falls in: no zone at all" appears, the origin is probably not at the anchor point or the axes are wrong (export with
+Y Up). Without `--check` the same command writes `my_piece.bt3acc` (what the game loads); you do not need to send it.

## 8. What the piece looks like in the game

The game draws it with the character's own light and cartoon shading and the black outline. It does not flash red with
the character when hit. It is not drawn on a fused character (back after the fusion ends). It is the same for every
player online (no adjustment per player).
