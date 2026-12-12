# Talkputer field recorder shell for Cardputer ADV

A chunky 80s-style cassette-recorder shell for the Cardputer ADV. The Cardputer snaps into a rounded silver body. Along the top edge is a deck of piano-style keys, and the **red REC key is a real button**: it pushes a plunger straight into the Cardputer's top-right side button (G0), next to the Stamp module. Hold it facing out in your **left hand**, with your fingers wrapped around the body. Your index finger rests on the red key at the top-right.

The shell was designed around M5Stack's published 3D model of the Cardputer ADV and checked against it:
- Nothing collides with the device.
- The plunger's tip lands on the flat middle of G0's key. A full press of the red key travels 1.1 mm: about 0.7 mm to reach the key, then a 0.4 mm press, and no further.

## Parts

| File | Colour | Print orientation (as exported) | Notes |
|---|---|---|---|
| `talkputer_body.stl` | Silver / light grey | Floor down | About 69 × 95 × 23 mm. No supports needed. |
| `talkputer_rec_key.stl` | **Red** | Key face down | The REC key. |
| `talkputer_rec_plunger.stl` | Any | Lying flat | The small part that slides through the deck. |
| `talkputer_key_bar.stl` | Dark grey / black | Plate down, keys up | Three decorative piano keys (stop, play, fast-forward). |

**Suggested settings:** PLA or PETG, 0.2 mm layers (0.12–0.16 mm makes the engraved text crisper), 3 walls, 20% infill, no supports.

## Assembly

1. **Plunger first.** From inside the empty shell, push the plunger's long end out through the small square hole at the top-right of the deck. Its wide flange stays on the inside.
2. **Red key.** Press the red key onto the plunger end sticking out of the deck. Use a tiny drop of glue if it's loose. Don't glue the plunger to the shell.
3. **Key bar.** Glue the dark key bar into the shallow pocket next to the red key.
4. **Cardputer.** Line up the four LEGO holes on the back of the Cardputer (along its screen edge) with the four pegs in the shell. Press it straight down until the lips on the keyboard side and ends click over its edges.
5. **Optional screws.** For a hold that never comes loose, put two **M2 × 5 mm countersunk screws** through the holes in the back of the shell into the Cardputer's brass inserts. Don't overtighten them.
6. **To remove it:** take out the screws if you used them. Then pull the long keyboard-side wall outward a little and lift the keyboard edge first. The pegs slide out of their holes.

Pressing the red key pushes G0. The Cardputer's button springs the key back out.

**Peg fit:** the pegs are 4.7 mm for the 4.9 mm LEGO holes. If they're too tight or too loose on your printer, change `PEG_D` in `build_recorder.py` and rebuild, or ask for adjusted files.

## What stays open

- **Screen and keyboard:** fully open.
- **Right end:** USB-C and the speaker.
- **Left end:** the side port openings.
- **Through the top deck:** the microSD slot (under the dark keys).
- **Power switch:** a wide finger slot in the top deck (about 16 mm, open from the front with rounded edges) lets you reach in with a fingertip and flick the switch.
- **Also covered:** the expansion (EXT) header on the back edge.

**Extras:** a wrist-strap loop on the bottom-right corner, tape reels engraved on the back, and TALKPUTER and REC engraved on the top strip.

## Adjusting

All dimensions live in `build_recorder.py` (in this folder). It needs Python with `numpy`, `trimesh`, `manifold3d` and `matplotlib`.
- `CLR` is the fit gap, 0.25 mm per side.
- `TRAVEL` is how far the red key moves.
- The plunger's rest gap is set by `TIP_FRONT`.
- Set `HANDLE = True` to bring back the optional finger loop on the back.
