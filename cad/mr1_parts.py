#!/usr/bin/env python3
"""
MR-1 front panel and small parts, parametric.
Printer: Flashforge Adventurer 5M Pro (220 x 220 x 220 mm).

Run:  python3 mr1_parts.py            -> writes STL files + mr1_front.svg into ./out
Needs: pip install manifold3d numpy matplotlib

All sizes in mm. Values marked MEASURE are estimates until the Waveshare
7.9" DSI screen is in hand: measure them with calipers and run the script again.

Model coordinates: built "front up" (front face at z = D, back open at z = 0),
x to the right and y up as seen from the front. STLs are exported flipped so the
front face lies on the bed.
"""
import os, sys, math
import numpy as np
from manifold3d import Manifold, CrossSection, JoinType, FillRule, set_circular_segments

set_circular_segments(64)

# ---------------------------------------------------------------- parameters
SG_W, SG_H = 208.5, 69.75  # glass, calipers 4 Dec (drawing: 207.78 x 69.80; pocket uses the larger)
SG_T       = 7.3           # glass front to the LCD module's flat back, calipers 5 Dec
                            # (of which cover glass 1.5 + touch sensor glass 0.7, glued together)
CLIP_GAP   = 1.5           # clip posts stop this far short of the screen back, so the
                            # screws always pull the clips onto it: works for SG_T 4.5 .. 8
AA_W, AA_H = 191.08, 60.40 # lit area, Waveshare drawing: borders 8.35 sides, 4.70 top and bottom
AA_DX, AA_DY = 0.0, 0.0    # centred both ways (Waveshare drawing)
ACR_T      = 2.0           # smoked acrylic window
FIT        = 0.3           # clearance per side for glass / acrylic

FT    = 2.4    # front face thickness
WALL  = 2.4    # side wall thickness
D     = 15.0   # panel depth (front face to back edge of the lip)
R     = 7.0    # outer corner radius
H     = 112.0  # panel height
TOP_M = 9.6    # outer top edge to top of the screen pocket

BTN       = 9.5     # LED push button, square, used as it comes (no printed cap)
KEY_HOLE  = BTN + 0.5   # square hole the button's own lit cap pokes through
KEY_PITCH = 20.32   # 8 holes on 2.54 mm perfboard
KEYS      = ["A", "B", "WIDE", "HOLD", "RESET"]
BTN_H     = 11.85   # button: perfboard top to the top of its cap        MEASURE
BTN_PROUD = 1.0     # how far the button tops stand in front of the face

ENC_HOLE  = 7.4     # EC11 M7 bushing
KNOB_D    = 22.0
SHAFT_D, SHAFT_FLAT = 6.1, 4.6   # EC11 D-shaft (6 mm, flat at 4.5)

PILOT = 2.6   # pilot hole for M3 self-tapping screws into PETG (or PLA)
CLEAR = 3.3   # M3 clearance hole
BOSS  = 7.0

ENGRAVE = 0.4
TEXT_FONT = "DejaVu Sans"

BED = 220.0

# back shell: a wedge behind the panel. World frame for the shell: x right,
# yw toward the back, zw up, desk at zw = 0, the panel's back-bottom edge at yw = 0.
TILT    = 12.0    # front face leans back from vertical
BACK_A  = 12.0    # back wall leans forward from vertical
BASE_D  = 66.0    # desk depth, panel back-bottom edge to the foot of the back wall
SHELL_T = 2.4
TONGUE_L, TONGUE_T, TONGUE_FIT = 2.0, 1.6, 0.25   # locating lip that slides into the panel
SEAT    = 4.0     # screw head seat this far behind the joint: M3 x 12 self-tappers
HEAD_D  = 6.5     # screwdriver / head channel

NANO      = 50.0              # ESP32-P4-NANO, Waveshare drawing: 50 x 50, holes 45.1 apart
NANO_HOLE = 45.1
NANO_X0, NANO_Y0 = 45.0, 8.0  # board's left and front edges (world x, yw); USB-C edge faces back
NANO_DRILL = 2.9              # M2.5 through the floor
NANO_PILOT = 2.2              # spacer hole: a short M2.5 screw down through the board cuts its own thread
NANO_PEG, NANO_PEG_L = 2.4, 2.0   # peg under the spacer drops into the floor hole; the spacer is glued down
NANO_UP   = 5.0               # spacer height under the board
USB_W, USB_H = 13.0, 8.0      # opening for the USB-C plug's overmould
USB_ZC    = SHELL_T + NANO_UP + 1.6 + 1.6   # centre of the receptacle above the desk

BAR     = (130.0, 30.0, 10.0) # steel flat bar ballast, lies on the floor against the back wall
BAR_X0  = -94.0
FOOT_D, FOOT_DEPTH = 10.5, 1.0
FEET    = [(sx * 80.0, yw) for sx in (-1, 1) for yw in (10.0, 56.0)]

# ------------------------------------------------------------- derived layout
W = SG_W + 2 * FIT + 2 * WALL                 # panel width follows the screen
POCKET_W, POCKET_H = SG_W + 2 * FIT, SG_H + 2 * FIT
y_top = H / 2
POCKET_CY = y_top - TOP_M - POCKET_H / 2
pocket_bot = POCKET_CY - POCKET_H / 2
STACK = ACR_T + SG_T                          # acrylic + screen behind the face
face_back = D - FT
screen_back = face_back - STACK

ROW_Y = pocket_bot - 1.6 - 6.8 - 7.3          # rib, clip boss band, half a key
ENC_X = W / 2 - 22.0
KEY_X = [KEY_PITCH * (i - (len(KEYS) - 1) / 2) for i in range(len(KEYS))]   # centred under the screen
CLIP_X = [-(SG_W / 2 - 30), (SG_W / 2 - 30)]   # clear of the encoder body
CLIP_Y = [POCKET_CY + POCKET_H / 2 + 3.6, pocket_bot - 1.6 - 3.4]
PCB_Z  = D + BTN_PROUD - BTN_H                 # top face of the control perfboard
PCB_BOSS_X = [KEY_X[0] - 13.97, KEY_X[-1] + 13.97]   # 5.5 perfboard holes outside the end keys
CORNER = [(sx * (W / 2 - 6.0), sy) for sx in (-1, 1) for sy in (y_top - 6.0, -H / 2 + 6.0)]


# ------------------------------------------------------------------- helpers
def rrect(w, h, r):
    r = min(r, w / 2 - 0.01, h / 2 - 0.01)
    return CrossSection.square((w - 2 * r, h - 2 * r), center=True).offset(r, JoinType.Round)

def slab(cs, z0, z1):
    return cs.extrude(z1 - z0).translate((0, 0, z0))

def cyl(d, z0, z1, x=0, y=0):
    return Manifold.cylinder(z1 - z0, d / 2, d / 2).translate((x, y, z0))

def text_cs(s, size, x, y, anchor="center"):
    from matplotlib.textpath import TextPath
    from matplotlib.font_manager import FontProperties
    tp = TextPath((0, 0), s, size=size, prop=FontProperties(family=TEXT_FONT, weight="bold"))
    polys = [p for p in tp.to_polygons() if len(p) > 2]
    if not polys:
        return CrossSection()
    cs = CrossSection([np.asarray(p, dtype=float) for p in polys], FillRule.EvenOdd)
    (x0, y0, x1, y1) = cs.bounds()
    dx = {"center": -(x0 + x1) / 2, "left": -x0, "right": -x1}[anchor]
    return cs.translate((x + dx, y - (y0 + y1) / 2))

def flip_for_print(m):
    """Rotate 180 degrees about X so the front face sits on the bed, then drop to z=0."""
    m = m.rotate((180, 0, 0))
    (x0, y0, z0, x1, y1, z1) = m.bounding_box()
    return m.translate((-(x0 + x1) / 2, -(y0 + y1) / 2, -z0))

def write_stl(m, path):
    mesh = m.to_mesh()
    v = np.asarray(mesh.vert_properties)[:, :3]
    t = np.asarray(mesh.tri_verts)
    tri = v[t]
    n = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0])
    n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
    rec = np.zeros(len(t), dtype=[("n", "<f4", 3), ("v", "<f4", (3, 3)), ("a", "<u2")])
    rec["n"], rec["v"] = n, tri
    with open(path, "wb") as f:
        f.write(b"MR-1 studiobehr".ljust(80, b" "))
        f.write(np.uint32(len(t)).tobytes())
        f.write(rec.tobytes())
    return len(t)


# ------------------------------------------------------------- front panel
def front_panel():
    outer = rrect(W, H, R)
    inner = rrect(W - 2 * WALL, H - 2 * WALL, R - WALL)
    body = slab(outer, 0, D) - slab(inner, 0, face_back)          # face + lip

    # screen and acrylic locating ribs (top and bottom; the side walls do the sides)
    for y in (POCKET_CY + POCKET_H / 2 + 0.8, pocket_bot - 0.8):
        body += slab(CrossSection.square((POCKET_W, 1.6), center=True).translate((0, y)),
                     screen_back + 1.0, face_back)

    # bosses: screen clips, control board, back shell
    for x in CLIP_X:
        for y in CLIP_Y:
            body += cyl(BOSS, screen_back + CLIP_GAP, face_back, x, y)
    for x in PCB_BOSS_X:
        body += cyl(BOSS, PCB_Z, face_back, x, ROW_Y)
    for (x, y) in CORNER:
        body += cyl(BOSS, 0, face_back, x, y)

    # window, key holes, encoder hole
    win = rrect(AA_W + 2.0, AA_H + 2.0, 1.5).translate((AA_DX, POCKET_CY + AA_DY))
    body -= slab(win, face_back - 0.01, D + 1)
    body -= slab(CrossSection.square((POCKET_W, POCKET_H), center=True).translate((0, POCKET_CY)),
                 screen_back - 1, face_back)                     # pocket for glass + acrylic
    for x in KEY_X:
        body -= slab(rrect(KEY_HOLE, KEY_HOLE, 0.8).translate((x, ROW_Y)), -1, D + 1)
    body -= cyl(ENC_HOLE, -1, D + 1, ENC_X, ROW_Y)

    # pilot holes
    for x in CLIP_X:
        for y in CLIP_Y:
            body -= cyl(PILOT, screen_back + CLIP_GAP - 1, face_back - 0.8, x, y)
    for x in PCB_BOSS_X:
        body -= cyl(PILOT, PCB_Z - 1, face_back - 0.8, x, ROW_Y)
    for (x, y) in CORNER:
        body -= cyl(PILOT, -1, face_back - 0.8, x, y)

    # engraving on the front face: legends and nameplate
    eng = CrossSection()
    for x, k in zip(KEY_X, KEYS):
        eng += text_cs(k, 2.6, x, ROW_Y - KEY_HOLE / 2 - 3.2)
    eng += text_cs("studiobehr", 4.2, -W / 2 + 9.0, ROW_Y + 2.6, "left")
    eng += text_cs("mr-1", 3.4, -W / 2 + 9.0, ROW_Y - 3.4, "left")
    body -= slab(eng, D - ENGRAVE, D + 1)
    return body


def knob():
    h = 13.0
    k = cyl(KNOB_D, 0, h)
    k -= slab(CrossSection.circle(KNOB_D / 2 + 1) - CrossSection.circle(KNOB_D / 2 - 1.2), -1, 2.0)
    # knurl: shallow vertical grooves
    for i in range(36):
        a = 2 * math.pi * i / 36
        groove = Manifold.cube((1.0, 1.0, h - 3.0)).translate((-0.5, -0.5, 2.0)).rotate((0, 0, math.degrees(a)))
        k -= groove.translate((math.cos(a) * (KNOB_D / 2), math.sin(a) * (KNOB_D / 2), 0))
    # D-shaft bore, 10 mm deep from the underside
    bore = CrossSection.circle(SHAFT_D / 2) - CrossSection.square((SHAFT_D, SHAFT_D), center=True) \
        .translate((0, SHAFT_FLAT - SHAFT_D / 2 + SHAFT_D / 2))
    k -= slab(bore, -1, 10.0)
    # pointer line on top
    k -= Manifold.cube((1.2, KNOB_D / 2 - 3.0, 1.0)).translate((-0.6, 2.0, h - 0.6))
    return k


def screen_clip():
    plate = rrect(12.0, 15.0, 2.0)
    c = slab(plate, 0, 3.0)
    c -= cyl(CLEAR, -1, 4, 0, -2.0)
    return c


# ---------------------------------------------------------------- back shell
_s, _c = math.sin(math.radians(TILT)), math.cos(math.radians(TILT))
BIG = 1000.0

def to_world(m):
    """Panel frame (front face at z = D, back edge at z = 0) -> shell world frame."""
    return m.transform([[1, 0, 0, 0],
                        [0, _s, -_c, 56.0 * _s],
                        [0, _c, _s, 56.0 * _c]])

def world_pt(x, y, z):
    return (x, (y + H / 2) * _s - z * _c, (y + H / 2) * _c + z * _s)

def above(zw):
    return Manifold.cube((BIG, BIG, BIG)).translate((-BIG / 2, -BIG / 2, zw))

def before_back(inset):
    """Everything in front of the back wall plane, moved forward by inset."""
    a = math.radians(BACK_A)
    n = (0, math.cos(a), math.sin(a))
    h = Manifold.cube((BIG, BIG, BIG)).translate((-BIG / 2, -BIG, -BIG / 2)).rotate((BACK_A, 0, 0))
    return h.translate((0, BASE_D - inset * n[1], -inset * n[2]))

def back_shell():
    outer_cs = rrect(W, H, R)
    inner_cs = rrect(W - 2 * WALL, H - 2 * WALL, R - WALL)
    outer = to_world(slab(outer_cs, -300, 0)) ^ above(0) ^ before_back(0)
    cavity = to_world(slab(inner_cs, -300, 1)) ^ above(SHELL_T) ^ before_back(SHELL_T)
    body = outer - cavity

    # tongue: slides 2 mm into the panel's back opening; sides and top only, clear of
    # the corner bosses, the screen clips and the control board along the bottom
    ring_out = rrect(W - 2 * WALL - 2 * TONGUE_FIT, H - 2 * WALL - 2 * TONGUE_FIT, R - WALL - TONGUE_FIT)
    ring_in = rrect(W - 2 * WALL - 2 * (TONGUE_FIT + TONGUE_T), H - 2 * WALL - 2 * (TONGUE_FIT + TONGUE_T), 1.0)
    keep = (CrossSection.square((20, 76), center=True).translate((W / 2, 0))
            + CrossSection.square((20, 76), center=True).translate((-W / 2, 0))
            + CrossSection.square((124, 20), center=True).translate((0, H / 2)))
    body += to_world(slab((ring_out - ring_in) ^ keep, 0, TONGUE_L)
                     + slab((inner_cs - ring_in) ^ keep, -3, 0))

    # corner columns: screws run from inside the shell into the panel's corner bosses
    for (x, y) in CORNER:
        sq = CrossSection.square((9 + 40, 9 + 40), center=True).translate(
            (x + math.copysign(20, x), y + math.copysign(20, y)))
        body += to_world(slab(sq ^ outer_cs, -300, 0)) ^ outer

    # ballast: two end fins locate the bar; it is hot-glued against floor and back wall
    for x0 in (BAR_X0 - 2.3, BAR_X0 + BAR[0] + 0.3):
        body += Manifold.cube((2.0, 60.0, SHELL_T + 8.0)).translate((x0, 20.0, 0)) ^ outer

    # cuts that go through everything: screw holes and head channels, NANO bolts,
    # USB-C opening, feet recesses
    for (x, y) in CORNER:
        body -= to_world(cyl(CLEAR, -SEAT, 1, x, y) + cyl(HEAD_D, -300, -SEAT, x, y))
    for dx in (0, NANO_HOLE):
        for dy in (0, NANO_HOLE):
            body -= cyl(NANO_DRILL, -1, SHELL_T + 1, NANO_X0 + 2.45 + dx, NANO_Y0 + 2.45 + dy)
    usb = slab(rrect(USB_W, USB_H, 3.0), 0, 40).rotate((-90, 0, 0))
    body -= usb.translate((NANO_X0 + NANO / 2, BASE_D - 25, USB_ZC))
    for (x, yw) in FEET:
        body -= cyl(FOOT_D, -1, FOOT_DEPTH, x, yw)
    return body

def nano_spacer():
    """Glue-in spacer: peg into the floor's NANO_DRILL hole, blind pilot from the top. Exported top-down (flat face on the bed)."""
    m = cyl(6.0, 0, NANO_UP) + cyl(NANO_PEG, -NANO_PEG_L, 0.01) - cyl(NANO_PILOT, NANO_UP - 4.0, NANO_UP + 1)   # 4 deep: M2.5 x 5 goes 3.4 in
    return m.rotate((180, 0, 0)).translate((0, 0, NANO_UP))

def flip_shell_for_print(m):
    """Back wall down on the bed: every other face then leans 24 degrees or less."""
    m = m.rotate((-90 - BACK_A, 0, 0))
    (x0, y0, z0, x1, y1, z1) = m.bounding_box()
    return m.translate((-(x0 + x1) / 2, -(y0 + y1) / 2, -z0))


# ------------------------------------------------------------ front drawing
def front_svg(path):
    """Front view, true scale (1 unit = 1 mm), for the plan page."""
    s = []
    pad = 14
    vb = (-W / 2 - pad, -H / 2 - pad - 10, W + 2 * pad, H + 2 * pad + 22)
    Y = lambda y: -y
    def rr(x, y, w, h, r, cls):
        s.append(f'<rect x="{x - w/2:.2f}" y="{Y(y) - h/2:.2f}" width="{w:.2f}" height="{h:.2f}" rx="{r}" class="{cls}"/>')
    rr(0, 0, W, H, R, "pnl")
    rr(0, POCKET_CY, POCKET_W, POCKET_H, 0, "hid")
    rr(AA_DX, POCKET_CY + AA_DY, AA_W + 2, AA_H + 2, 1.5, "win")
    for x, k in zip(KEY_X, KEYS):
        rr(x, ROW_Y, KEY_HOLE, KEY_HOLE, 0.8, "hole")
        s.append(f'<text x="{x:.2f}" y="{Y(ROW_Y - KEY_HOLE/2 - 3.2) + 1:.2f}" class="lg">{k}</text>')
    s.append(f'<circle cx="{ENC_X:.2f}" cy="{Y(ROW_Y):.2f}" r="{ENC_HOLE/2}" class="hole"/>')
    s.append(f'<circle cx="{ENC_X:.2f}" cy="{Y(ROW_Y):.2f}" r="{KNOB_D/2}" class="hid"/>')
    for x in CLIP_X:
        for y in CLIP_Y:
            s.append(f'<circle cx="{x:.2f}" cy="{Y(y):.2f}" r="{BOSS/2}" class="hid"/>')
    for x in PCB_BOSS_X:
        s.append(f'<circle cx="{x:.2f}" cy="{Y(ROW_Y):.2f}" r="{BOSS/2}" class="hid"/>')
    for (x, y) in CORNER:
        s.append(f'<circle cx="{x:.2f}" cy="{Y(y):.2f}" r="{BOSS/2}" class="hid"/>')
    s.append(f'<text x="{-W/2 + 9:.2f}" y="{Y(ROW_Y + 2.6) + 1.5:.2f}" class="np">studiobehr</text>')
    s.append(f'<text x="{-W/2 + 9:.2f}" y="{Y(ROW_Y - 3.4) + 1.2:.2f}" class="np2">mr-1</text>')
    # dimensions
    yb = H / 2 + 7
    s.append(f'<path d="M{-W/2:.2f} {Y(-yb):.2f}H{W/2:.2f}" class="dim"/>')
    s.append(f'<text x="0" y="{Y(-yb) + 5.5:.2f}" class="dt">{W:.1f}</text>')
    xr = W / 2 + 7
    s.append(f'<path d="M{xr:.2f} {Y(H/2):.2f}V{Y(-H/2):.2f}" class="dim"/>')
    s.append(f'<text x="{xr + 2:.2f}" y="1.5" class="dt" text-anchor="start">{H:.0f}</text>')
    s.append(f'<text x="{AA_DX:.2f}" y="{Y(POCKET_CY) + 1.5:.2f}" class="wl">window {AA_W + 2:.1f} × {AA_H + 2:.1f}</text>')
    s.append(f'<text x="{AA_DX:.2f}" y="{Y(POCKET_CY) + 7:.2f}" class="wl2">acrylic + screen pocket {POCKET_W:.1f} × {POCKET_H:.1f} behind</text>')
    svg = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{vb[0]:.1f} {vb[1]:.1f} {vb[2]:.1f} {vb[3]:.1f}" '
           f'role="img" aria-label="MR-1 front panel, front view with dimensions">' + "".join(s) + "</svg>")
    open(path, "w").write(svg)


# --------------------------------------------------------------------- main
if __name__ == "__main__":
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "out")
    os.makedirs(out, exist_ok=True)
    if W > BED - 4 or H > BED - 4:
        sys.exit(f"Panel {W:.1f} x {H:.1f} does not fit the 220 mm bed with margin")
    parts = {
        "mr1_front_panel.stl": flip_for_print(front_panel()),
        "mr1_knob.stl": knob(),
        "mr1_screen_clip.stl": screen_clip(),
        "mr1_nano_spacer.stl": nano_spacer(),
    }
    shell = back_shell()
    # self-checks: nothing may collide with the shell
    panel_w = to_world(front_panel())
    nano_w = Manifold.cube((NANO, NANO, 1.6 + 13.5)).translate((NANO_X0, NANO_Y0, SHELL_T + NANO_UP))
    bar_w = Manifold.cube(BAR).translate((BAR_X0, BASE_D - 6.0 - BAR[1], SHELL_T))
    for what, m in (("panel", panel_w), ("NANO + parts", nano_w), ("ballast bar", bar_w)):
        v = (shell ^ m).volume()
        assert v < 1.0, f"back shell collides with the {what}: {v:.1f} mm3"
    printed = flip_shell_for_print(shell)
    bed_area = printed.slice(0.05).area()
    assert bed_area > 0.8 * W * 100, f"back wall is not flat on the bed ({bed_area:.0f} mm2)"
    (x0, y0, z0, x1, y1, z1) = printed.bounding_box()
    if x1 - x0 > BED - 4 or y1 - y0 > BED - 4:
        sys.exit(f"Back shell {x1-x0:.1f} x {y1-y0:.1f} does not fit the bed")
    parts["mr1_back_shell.stl"] = printed
    for name, m in parts.items():
        (x0, y0, z0, x1, y1, z1) = m.bounding_box()
        m = m.translate((0, 0, -z0))
        n = write_stl(m, os.path.join(out, name))
        print(f"{name:24s} {x1-x0:7.1f} x {y1-y0:6.1f} x {z1-z0:5.1f} mm  {n:6d} tris  genus {m.genus()}")
    front_svg(os.path.join(out, "mr1_front.svg"))
    print(f"panel W={W:.1f} H={H:.1f} D={D}  pocket {POCKET_W:.1f}x{POCKET_H:.1f}  acrylic cut {SG_W:.1f}x{SG_H:.1f}")
    print(f"keys x={[round(x,2) for x in KEY_X]} row y={ROW_Y:.2f}  enc x={ENC_X:.2f}")
    print(f"control board standoff: {face_back - PCB_Z:.2f} mm behind the face; board bosses {PCB_BOSS_X[1]-PCB_BOSS_X[0]:.2f} mm apart")
