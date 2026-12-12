"""
TALKPUTER "Field Recorder" shell for the M5Stack Cardputer ADV
An original chunky 80s cassette-recorder design.

The Cardputer lies face-up in a rounded two-tier body. Along the top edge is a
deck with piano-style keys; the red REC key is a real plunger that pushes the
Cardputer's top-right side button (G0).

Device coordinates (M5Stack Cardputer-Adv.stl, assembled):
  x: -27 screen/top edge .. +27 keyboard edge
  y: -42 left end .. +42 right end (USB-C)
  z: -9 back .. +10.68 top face
"""
import sys, numpy as np, trimesh
import manifold3d as m3d
from matplotlib.textpath import TextPath
from matplotlib.font_manager import FontProperties

OUT = sys.argv[1] if len(sys.argv) > 1 else "."

# ---------------- fit ----------------
CLR = 0.25
WALL = 2.4
HANDLE = False                          # optional back finger loop (off: the body is easy to hold as is)
MAGNETS = True                          # sealed-in 6x2 mm magnets in the floor (pause the print to add them)
FLOOR = 5.0 if HANDLE else (4.0 if MAGNETS else 2.0)
Z0 = -9.0 - CLR - FLOOR                 # print bed
IX, IY = 27.0 + CLR, 42.0 + CLR         # pocket half sizes
OY = IY + WALL
OX_KB = IX + WALL                       # keyboard-side outer face
DECK_X = -39.5                          # outer face of the key deck (top of the recorder)
TOP_HI = 12.0                           # upper tier (around the screen)
TOP_LO = 8.6                            # lower tier (around the keyboard)
TIER_X = -4.5                           # where the face steps down
R_BODY = 3.2

# ---------------- side button (measured from the model) ----------------
# G0 is on the top edge, top-RIGHT, next to the Stamp module (measured from the model)
BTN_Y, BTN_Z = 20.0, 4.0              # centre of the key's raised middle (checked against a real ADV)
BTN_FACE_X = -26.5                       # that middle sits 0.5 mm into the edge
# power switch: oval opening on the top edge, slides sideways
SW_Y0, SW_Y1, SW_Z0, SW_Z1 = 5.25, 12.25, 1.25, 6.25

# ---------------- helpers ----------------
def box(x0, x1, y0, y1, z0, z1):
    return m3d.Manifold.cube([x1 - x0, y1 - y0, z1 - z0]).translate([x0, y0, z0])

def hull(*ms):
    return m3d.Manifold.batch_hull(list(ms))

def sph(x, y, z, r, seg=40):
    return m3d.Manifold.sphere(r, seg).translate([x, y, z])

def rbox(x0, x1, y0, y1, z0, z1, r):
    return hull(*[sph(x, y, z, r) for x in (x0 + r, x1 - r) for y in (y0 + r, y1 - r) for z in (z0 + r, z1 - r)])

def rrect(hx, hy, r, z0, z1, cx=0.0, cy=0.0, seg=48):
    cs = m3d.CrossSection.square([2 * (hx - r), 2 * (hy - r)], center=True).offset(r, m3d.JoinType.Round, 2.0, seg)
    return m3d.Manifold.extrude(cs, z1 - z0).translate([cx, cy, z0])

def cyl_x(r, x0, x1, y, z, seg=40):
    return m3d.Manifold.cylinder(x1 - x0, r, r, seg).rotate([0, 90, 0]).translate([x0, y, z])

def cyl_z(r, x, y, z0, z1, seg=48):
    return m3d.Manifold.cylinder(z1 - z0, r, r, seg).translate([x, y, z0])

def text_cs(s, height, weight="bold", style="normal"):
    fp = FontProperties(family="DejaVu Sans", weight=weight, style=style)
    tp = TextPath((0, 0), s, size=height, prop=fp)
    from matplotlib.path import Path
    polys = [np.asarray(p[:-1], float) for p in tp.to_polygons(closed_only=True) if len(p) >= 4]
    def area(q):
        return 0.5 * np.sum(q[:, 0] * np.roll(q[:, 1], -1) - np.roll(q[:, 0], -1) * q[:, 1])
    fixed = []
    for i, q in enumerate(polys):
        depth = sum(Path(o).contains_point(q[0]) for j, o in enumerate(polys) if j != i)
        want_ccw = (depth % 2 == 0)                 # outer contours CCW, holes CW
        fixed.append(q if (area(q) > 0) == want_ccw else q[::-1])
    cs = m3d.CrossSection(fixed)
    b = cs.bounds()
    return cs.translate([-(b[0] + b[2]) / 2, -(b[1] + b[3]) / 2])

def engrave_top(cs, cx_dev, cy_dev, ztop, depth):
    """Engrave 2-D text/shape onto a face pointing +z. Text 'up' = -x (top of recorder), 'right' = +y."""
    m = m3d.Manifold.extrude(cs, depth + 0.02)
    # 2D (u,v) -> device (y=u, x=-v): rotate +90 about z maps (u,v)->( -v, u)
    m = m.rotate([0, 0, 90])
    return m.translate([cx_dev, cy_dev, ztop - depth])

def poly_cs(pts):
    return m3d.CrossSection([np.asarray(pts, float)])

# ======================================================================
# BODY
# ======================================================================
body = rbox(DECK_X, OX_KB, -OY, OY, Z0, TOP_HI, R_BODY)
# step the face down to the lower tier around the keyboard (45 degree bevel)
body = body - hull(box(TIER_X, 80, -80, 80, TOP_LO, 40), box(TIER_X - (TOP_HI - TOP_LO), 80, -80, 80, TOP_HI, 40))
# soften the step's outer corners a touch
# pocket (screen-side corners of the device are nearly square)
pocket = rrect(IX, IY, 3.0 + CLR, Z0 + FLOOR, 40) + box(-IX, -IX + 6, -IY, IY, Z0 + FLOOR, 40)
body = body - pocket

# ---- retaining lips ----
LIP_HI_Z = 10.68 + 0.22                 # over the screen-side rim
LIP_LO_Z = 7.0 + 0.2                    # over the keyboard-side rim and ends
def ramp_lip(x0, x1, y0, y1, z0, z1, face, axis):
    base = box(x0, x1, y0, y1, z0, z0 + 0.35)
    if axis == "x":
        top = box(min(face, face + 0.01) - 0.05, max(face, face + 0.01) + 0.05, y0, y1, z1 - 0.01, z1)
    else:
        top = box(x0, x1, face - 0.05, face + 0.05, z1 - 0.01, z1)
    return hull(base, top)

# No lip along the screen edge any more: the Cardputer presses straight down onto
# the LEGO pegs, and these three lips snap over its keyboard-side and end rims.
lips = (
    ramp_lip(IX - 1.0, IX + 0.5, -IY + 4, IY - 4, LIP_LO_Z, TOP_LO, IX + 0.3, "x")           # keyboard lip
    + ramp_lip(-3.0, IX - 3.5, IY - 0.8, IY + 0.5, LIP_LO_Z, TOP_LO, IY + 0.3, "y")          # right end
    + ramp_lip(-3.0, IX - 3.5, -IY - 0.5, -IY + 0.8, LIP_LO_Z, TOP_LO, -IY - 0.3, "y")       # left end
)
SNAP_LIPS = False                        # off: the lips held so tightly the Cardputer was hard to remove.
                                         # It now sits on the LEGO pegs; magnets in the floor hold it down.
if SNAP_LIPS:
    body = body + (lips ^ rbox(DECK_X, OX_KB, -OY, OY, Z0, TOP_HI, R_BODY))

# ---- port windows ----
# right end: speaker grille + USB-C (one tall window), power switch below
body = body - box(-21.8, -10.2, IY - 1, OY + 1, 1.2, 40)
body = body - box(-20.5, -12.5, IY - 1, OY + 1, -6.8, -0.8)
# left end: Grove / side opening and the small slot next to it
body = body - box(-25.8, -12.2, -OY - 1, -IY + 1, -1.0, 6.0)
body = body - box(-10.8, -5.2, -OY - 1, -IY + 1, -0.8, 2.3)
# top edge (through the deck): microSD slot; finger slot over the power switch
body = body - box(DECK_X - 1, -IX + 1, -21.0, -6.5, -1.0, 2.0)   # lined up with a real ADV's card slot
# Wide finger slot over the power switch: it spans the whole gap between the
# piano keys and the REC key (~16 mm, a fingertip's width) and is open from the
# front, with rounded-off top edges, so a fingertip can drop in and flick the switch.
FS_Y0, FS_Y1 = 0.0, 14.7
body = body - box(DECK_X - 1, -IX + 1, FS_Y0, FS_Y1, SW_Z0 - 0.5, 40)
body = body - hull(box(DECK_X - 1, -IX + 1, FS_Y0, FS_Y1, TOP_HI - 2.0, TOP_HI - 1.99),
                   box(DECK_X - 1, -IX + 1, FS_Y0 - 1.6, FS_Y1 + 1.6, TOP_HI + 0.01, TOP_HI + 0.02))

# ======================================================================
# REC PLUNGER (pushes the side button)
# ======================================================================
PW = 3.0                                 # plunger width (y) - lands on the key's flat middle
STEM_H = 4.6
FL_H = 7.6
TIP_H = 2.4                              # presses only the key's flat middle (z 2.8..5.2)
TIP_FRONT = -IX - 0.05                   # flush with the pocket wall at rest
TIP_LEN = 2.0
FL_T = 1.5
TRAVEL = 1.1                             # ~0.7 mm to reach the key + ~0.4 mm press
STEP_X = TIP_FRONT - TIP_LEN - FL_T      # flange rests against this step
CAP_GAP = TRAVEL
CAP_X1 = DECK_X - CAP_GAP                # inner face of the red key at rest
CAP_T = 5.0
STEM_END = CAP_X1 - 3.0
# channel + flange recess in the deck
body = body - box(STEP_X, -IX + 0.5, BTN_Y - PW / 2 - 0.25, BTN_Y + PW / 2 + 0.25,
                  BTN_Z - FL_H / 2 - 0.3, BTN_Z + FL_H / 2 + 0.3)
body = body - box(DECK_X - 1, STEP_X + 0.01, BTN_Y - PW / 2 - 0.15, BTN_Y + PW / 2 + 0.15,
                  BTN_Z - STEM_H / 2 - 0.15, BTN_Z + STEM_H / 2 + 0.15)

def yslab(x0, x1, h):
    return box(x0, x1, BTN_Y - PW / 2, BTN_Y + PW / 2, BTN_Z - h / 2, BTN_Z + h / 2)

plunger = yslab(TIP_FRONT - TIP_LEN, TIP_FRONT, TIP_H) + yslab(STEP_X, STEP_X + FL_T, FL_H) \
    + yslab(STEM_END, STEP_X + 0.01, STEM_H)

# ======================================================================
# KEYS
# ======================================================================
KEY_Z0, KEY_Z1 = 2.6, 10.6
# red REC key (separate, red)
REC_Y0, REC_Y1 = BTN_Y - 4.7, BTN_Y + 4.7
rec = rbox(CAP_X1 - CAP_T, CAP_X1, REC_Y0, REC_Y1, BTN_Z - 6.2, BTN_Z + 6.2, 1.2)
rec = rec - box(STEM_END - 0.2, CAP_X1 + 1, BTN_Y - PW / 2 - 0.12, BTN_Y + PW / 2 + 0.12,
                BTN_Z - STEM_H / 2 - 0.12, BTN_Z + STEM_H / 2 + 0.12)
# engraved ring on the REC key face
ring = m3d.CrossSection.circle(2.6, 48) - m3d.CrossSection.circle(1.6, 48)
rec = rec - m3d.Manifold.extrude(ring, 0.6).rotate([0, -90, 0]).translate([CAP_X1 - CAP_T + 0.59, BTN_Y, BTN_Z])

# piano-key bar: 3 dark keys sitting in a shallow pocket in the deck
PLATE_Y0, PLATE_Y1 = -29.6, -0.6
PLATE_Z0, PLATE_Z1 = 2.5, 11.0
PLATE_T = 1.2
body = body - box(DECK_X - 0.01, DECK_X + PLATE_T, PLATE_Y0, PLATE_Y1, PLATE_Z0, PLATE_Z1)
keybar = box(DECK_X + 0.0, DECK_X + PLATE_T - 0.05, PLATE_Y0 + 0.15, PLATE_Y1 - 0.15, PLATE_Z0 + 0.15, PLATE_Z1 - 0.15)
key_ys = [(-29.0, -20.4), (-19.4, -10.8), (-9.8, -1.2)]
KEY_OUT = DECK_X - 4.4
symbols = [
    m3d.CrossSection.square([2.6, 2.6], center=True),                                   # stop
    poly_cs([[-1.4, -1.6], [-1.4, 1.6], [1.6, 0]]),                                    # play
    poly_cs([[-2.6, -1.4], [-2.6, 1.4], [-0.2, 0]]) + poly_cs([[0, -1.4], [0, 1.4], [2.4, 0]]),  # fast-forward
]
for (y0, y1), sym in zip(key_ys, symbols):
    k = rbox(KEY_OUT, DECK_X + 0.2, y0, y1, KEY_Z0, KEY_Z1, 1.0)
    # engrave symbol on the key face (face normal -x). 2D u->+y, v->+z
    # extrude along w, then map (u, v, w) -> (x = w, y = u, z = v): symbol on the key face
    s = m3d.Manifold.extrude(sym, 0.6).transform(
        [[0, 0, 1, KEY_OUT - 0.01], [1, 0, 0, (y0 + y1) / 2], [0, 1, 0, (KEY_Z0 + KEY_Z1) / 2]])
    keybar = keybar + k
    keybar = keybar - s

# ======================================================================
# DECORATION
# ======================================================================
# wordmark on the deck's front strip, small REC label over the red key, grille on the right
deck_cx = (DECK_X + (-IX)) / 2
body = body - engrave_top(text_cs("TALKPUTER", 4.6, style="italic"), deck_cx, -18.5, TOP_HI, 0.6)
body = body - engrave_top(text_cs("REC", 2.6), deck_cx, BTN_Y, TOP_HI, 0.5)
rdot = m3d.Manifold.extrude(m3d.CrossSection.circle(0.9, 24), 0.62).translate([deck_cx, BTN_Y + 5.2, TOP_HI - 0.6])
body = body - rdot
for i, xx in enumerate(np.linspace(DECK_X + 3.3, -IX - 2.3, 5)):
    body = body - box(xx - 0.55, xx + 0.55, 28.0, 40.0, TOP_HI - 0.8, TOP_HI + 1)

# back: two tape reels, a label panel and grille ribs
def reel(cx, cy):
    d = 0.7
    r = m3d.Manifold.extrude(m3d.CrossSection.circle(10.0, 64) - m3d.CrossSection.circle(8.4, 64), d)
    hub = m3d.Manifold.extrude(m3d.CrossSection.circle(3.4, 40), d)
    sp = m3d.Manifold()
    for k in range(3):
        sp = sp + box(-7.6, 7.6, -0.65, 0.65, 0, d).rotate([0, 0, 60 * k])
    return (r + hub + sp).translate([cx, cy, Z0 - 0.01])
# subtract each back feature on its own (more robust than one big union)
for item in (reel(2.0, -18.5), reel(2.0, 18.5)) if not HANDLE else (reel(-27.0, -18.5), reel(-27.0, 18.5)):
    body = body - item
    body.status()
for item in (
             rrect(4.0, 30.0, 1.5, Z0 - 0.01, Z0 + 0.7, cx=20.5, cy=0) - rrect(3.0, 29.0, 1.0, Z0 - 1, Z0 + 2, cx=20.5, cy=0),):
    body = body - item
    body.status()
for xx in (np.arange(-30.0, -22.0, 2.4) if not HANDLE else np.arange(7.0, 14.0, 2.4)):
    body = body - box(xx - 0.55, xx + 0.55, -24.0, 24.0, Z0 - 0.01, Z0 + 0.7)   # clear of the screw holes

# wrist-strap lug
# on the LEFT end (y < 0), keyboard-side corner: out of the way when it's held in the right hand
lug = rbox(13.0, 26.5, -OY - 6.0, -OY + 3.0, Z0, Z0 + 7.0, 2.2) - box(16.0, 23.5, -OY - 3.4, -OY - 1.2, Z0 - 1, Z0 + 10)
body = body + (lug - pocket)        # only trim the lug; keep the snap lips

# ---- slot for the back handle ----
# The handle runs ACROSS the middle of the back. Hold the recorder with your left hand behind it,
# fingers up through the loop and curled over the top: your index finger lands on REC.
# Half-dovetail (flat side toward the top) so both parts print without supports.
H_X0 = (DECK_X + OX_KB) / 2 - 6.5         # handle centred top-to-bottom on the back
DT_MOUTH, DT_WIDE, DT_DEPTH = 9.0, 13.0, 3.8
DT_CLR = 0.15
SLOT_Y0, SLOT_Y1 = -OY + 3.0, OY + 1.0   # closed at the left end, open at the right end
def half_dovetail(y0, y1, x0, mouth, wide, z0, depth):
    return hull(box(x0, x0 + mouth, y0, y1, z0, z0 + 0.01),
                box(x0, x0 + wide, y0, y1, z0 + depth - 0.01, z0 + depth))
if HANDLE:
  body = body - half_dovetail(SLOT_Y0, SLOT_Y1, H_X0 - DT_CLR, DT_MOUTH + 2 * DT_CLR, DT_WIDE + 2 * DT_CLR,
                            Z0 - 0.01, DT_DEPTH + DT_CLR + 0.01)

# ---- hold-down: LEGO pegs (the magnets below do the holding; no screws needed) ----
# The Cardputer ADV's back has four LEGO-compatible holes (4.9 mm) and two M2 brass
# inserts along its screen edge (measured from M5Stack's model).
LEGO_X = -23.0
LEGO_YS = (-36.0, -20.0, 20.0, 36.0)
PEG_D = 4.7                              # snug in a 4.9 mm hole; print a little bigger/smaller to tune
PEG_H = 3.0                              # how far the pegs reach into the holes
SCREW_YS = ()                          # M2 screw holes removed: the magnets hold it well
floor_top = Z0 + FLOOR
for y in LEGO_YS:
    shaft = m3d.Manifold.cylinder(PEG_H - 0.6, PEG_D / 2, PEG_D / 2, 48).translate([LEGO_X, y, floor_top - 0.01])
    tip = m3d.Manifold.cylinder(0.6, PEG_D / 2, PEG_D / 2 - 0.6, 48).translate([LEGO_X, y, floor_top + PEG_H - 0.61])
    body = body + shaft + tip
for y in SCREW_YS:
    # M2 countersunk screw from the back into the Cardputer's brass insert (M2 x 6-8 mm with the 4 mm floor)
    body = body - m3d.Manifold.cylinder(FLOOR + 2, 1.15, 1.15, 32).translate([LEGO_X, y, Z0 - 1])
    body = body - m3d.Manifold.cylinder(1.0, 2.05, 1.05, 32).translate([LEGO_X, y, Z0 - 0.01])

# ---- sealed magnet pockets (pause-and-insert) ----
# Three 6x2 mm round magnets along each short end, right under the Cardputer's own
# built-in magnet strips (found by the owner with test magnets: a ~21 mm strip along
# each end, toward the keyboard side). Closed over with a 0.4 mm skin.
MAG_D, MAG_H = 6.4, 2.4                  # pocket for a 6 x 2 mm magnet (0.4 mm headroom so the nozzle clears it)
MAG_TOP_SKIN = 0.8                       # 5 layers at 0.16 mm / 4 at 0.2 mm: smooth top over the bridge
# Heights (0.8 / 3.2 / 4.0 mm from the bed) are multiples of both 0.16 and 0.2 mm layers.
MAG_XS = (3.8, 11.0, 18.2)               # covers the internal magnet strip (x ~0.5..21.5)
MAG_Y = 38.8                             # tight against each end
MAG_Z1 = Z0 + FLOOR - MAG_TOP_SKIN       # pocket top (= where to pause, measured from the bed)
MAG_Z0 = MAG_Z1 - MAG_H
MAG_PAUSE_Z = MAG_Z1 - Z0
if MAGNETS:
    for sy in (-1, 1):
        for x in MAG_XS:
            body = body - m3d.Manifold.cylinder(MAG_H, MAG_D / 2, MAG_D / 2, 48).translate([x, sy * MAG_Y, MAG_Z0])
    print(f"magnet pockets: pause the print at {MAG_PAUSE_Z:.2f} mm (pocket floor at {MAG_Z0 - Z0:.2f} mm)")

shell = body

# ======================================================================
# BACK HANDLE (separate part, slides into the slot from the right end)
# ======================================================================
TONGUE_Y0, TONGUE_Y1 = SLOT_Y0 + 0.3, OY - 0.2
H_W = DT_WIDE                            # handle height along x
GAP = 19.0                               # finger room between the back and the grip
BAR = 9.0                                # grip thickness
POST = 6.0
hx0, hx1 = H_X0, H_X0 + H_W
tongue = half_dovetail(TONGUE_Y0, TONGUE_Y1, hx0, DT_MOUTH, DT_WIDE, Z0, DT_DEPTH)
post_a = rbox(hx0, hx1, TONGUE_Y0, TONGUE_Y0 + POST, Z0 - GAP - BAR, Z0 + 2.0, 2.5)
post_b = rbox(hx0, hx1, TONGUE_Y1 - POST, TONGUE_Y1, Z0 - GAP - BAR, Z0 + 2.0, 2.5)
bar = rbox(hx0, hx1, TONGUE_Y0, TONGUE_Y1, Z0 - GAP - BAR, Z0 - GAP, 3.0)
grip = post_a + post_b + bar
# four finger scallops; the first one sits behind the REC key for your index finger
for yy in (BTN_Y, BTN_Y + 18.5, BTN_Y + 37.0, BTN_Y + 55.5):
    grip = grip - m3d.Manifold.cylinder(H_W + 2, 6.0, 6.0, 48).rotate([0, 90, 0]).translate([hx0 - 1, yy, Z0 - GAP + 5.2])
grip = grip - box(-100, 100, -100, 100, Z0, 100)
handle = grip + tongue

# ======================================================================
# EXPORT
# ======================================================================
def to_tm(man):
    msh = man.to_mesh()
    return trimesh.Trimesh(vertices=np.asarray(msh.vert_properties)[:, :3], faces=np.asarray(msh.tri_verts), process=True)

parts = {"shell": shell, "plunger": plunger, "rec_key": rec, "key_bar": keybar}
if HANDLE:
    parts["handle"] = handle
T = {k: to_tm(v) for k, v in parts.items()}
for k, t in T.items():
    t.export(f"{OUT}/asm_{k}.stl")

R = trimesh.transformations.rotation_matrix
def place(t, M=None):
    t = t.copy()
    if M is not None:
        t.apply_transform(M)
    t.apply_translation([-(t.bounds[0][0] + t.bounds[1][0]) / 2, -(t.bounds[0][1] + t.bounds[1][1]) / 2, -t.bounds[0][2]])
    return t

printable = {
    "talkputer_body": place(T["shell"]),                                  # floor down
    "talkputer_rec_plunger": place(T["plunger"], R(np.pi / 2, [1, 0, 0])),  # on its flat side
}
# key bar: plate must be on the bed, key faces up
kb = T["key_bar"].copy(); kb.apply_transform(R(np.pi / 2, [0, 1, 0])); printable["talkputer_key_bar"] = place(kb)
# rec key: face (min x) on the bed
rk = T["rec_key"].copy(); rk.apply_transform(R(-np.pi / 2, [0, 1, 0])); printable["talkputer_rec_key"] = place(rk)
# handle: print lying flat on its top side - the loop is flat, no bridges or supports
if HANDLE:
    hd = T["handle"].copy(); hd.apply_transform(R(-np.pi / 2, [0, 1, 0])); printable["talkputer_back_handle"] = place(hd)
for k, t in printable.items():
    t.export(f"{OUT}/{k}.stl")
    print(f"{k:24s} watertight={t.is_watertight} size={np.round(t.extents, 1)} mm vol={t.volume / 1000:.1f} cm3")
