# Talkputer field recorder shell for Cardputer ADV

A chunky 80s-style cassette-recorder shell for the Cardputer ADV. The Cardputer snaps into a rounded silver body. Along the top edge is a deck of piano-style keys, and the **red REC key is a real button**: it pushes a plunger straight into the Cardputer's top-left side button (G0). Hold it facing out in your **left hand**, with your fingers wrapped around the body. Your index finger rests on the red key at the top-left.

The shell was designed around M5Stack's published 3D model of the Cardputer ADV and checked against it:
- Nothing collides with the device.
- At rest, the plunger sits 1.1 mm from the button. A full press of the red key travels 1.5 mm, which presses the button about 0.4 mm and no further.

## Parts

| File | Colour | Print orientation (as exported) | Notes |
|---|---|---|---|
| `talkputer_body.stl` | Silver / light grey | Floor down | About 69 × 95 × 23 mm. No supports needed. |
| `talkputer_rec_key.stl` | **Red** | Key face down | The REC key. |
| `talkputer_rec_plunger.stl` | Any | Lying flat | The small part that slides through the deck. |
| `talkputer_key_bar.stl` | Dark grey / black | Plate down, keys up | Three decorative piano keys (stop, play, fast-forward). |

**Suggested settings:** PLA or PETG, 0.2 mm layers (0.12–0.16 mm makes the engraved text crisper), 3 walls, 20% infill, no supports.

## Assembly

1. **Plunger first.** From inside the empty shell, push the plunger's long end out through the small square hole at the top-left of the deck. Its wide flange stays on the inside.
2. **Red key.** Press the red key onto the plunger end sticking out of the deck. Use a tiny drop of glue if it's loose. Don't glue the plunger to the shell.
3. **Key bar.** Glue the dark key bar into the shallow pocket next to the red key.
4. **Cardputer.** Tilt it and slide the **screen edge** in under the lip along the key deck, then press the keyboard side down until it clicks under the lips.
5. **To remove it:** pull the long keyboard-side wall outward a little and lift that side.

Pressing the red key pushes G0. The Cardputer's button springs the key back out.

## What stays open

- **Screen and keyboard:** fully open.
- **Right end:** USB-C, the speaker and the power switch.
- **Left end:** the side port openings.
- **Through the top deck:** the microSD slot (under the dark keys), a round window for the IR LED, and a pin hole for the reset button.
- **Covered:** only the expansion (EXT) header on the back edge.

**Extras:** a wrist-strap loop on the bottom-right corner, tape reels engraved on the back, and TALKPUTER and REC engraved on the top strip.

## Adjusting

All dimensions live in `build_recorder.py` (in this folder). It needs Python with `numpy`, `trimesh`, `manifold3d` and `matplotlib`.
- `CLR` is the fit gap, 0.25 mm per side.
- `TRAVEL` is how far the red key moves.
- The plunger's rest gap is set by `TIP_FRONT`.
- Set `HANDLE = True` to bring back the optional finger loop on the back.
