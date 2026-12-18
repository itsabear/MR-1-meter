#!/usr/bin/env python3
"""
MR-1 touch wedge: the screen fit of the printed front panel (mr1_parts.py), without keys
or knob, with the glass facing up at FACE_DEG from the desk.

Run:  python3 mr1_wedge.py    -> out/mr1w_front_frame.stl, out/mr1w_shell.stl, out/mr1w_side.png
Needs mr1_parts.py beside it (the measured screen numbers and helpers come from there).
The screen clips are the same part as before (mr1_screen_clip.stl). The NANO's risers are printed into the floor
now (no loose spacers), and the back wall is open beside the USB-C, where the board's BOOT and RESET buttons are.
"""
import os, sys, math
import numpy as np
from manifold3d import Manifold, CrossSection
from mr1_parts import (SG_W, SG_H, SG_T, AA_W, AA_H, AA_DX, AA_DY, FIT, FT, WALL, D, R,
                       CLIP_GAP, PILOT, CLEAR, BOSS, NANO, NANO_HOLE, NANO_PILOT, NANO_UP, USB_W, USB_H,
                       SHELL_T, TONGUE_L, TONGUE_T, TONGUE_FIT, SEAT, HEAD_D, BAR, FOOT_D, FOOT_DEPTH,
                       BED, rrect, slab, cyl, write_stl)

# ---------------------------------------------------------------- parameters
PILOT, CLEAR = 2.8, 3.4   # M3 machine screws (2.8 on the calipers): 2.8 prints about 2.6, so the screw cuts its thread; 3.4 clears
FACE_DEG = 52.0    # glass angle from the desk
ACR_T    = 0.0     # touch: the glass is the surface. 2.0 puts the smoked acrylic back (kills touch)
FLUSH    = False   # False: the glass sits behind a lip, as on the panel that fit (the flush print left it
                   # 1-1.5 mm short of the face, 5 Dec). True: glass level with the face; the clips are then a hard stop behind the LCD module, and a
                   # pad of thin double-sided tape on each clip holds the module to it. (No hidden ledge:
                   # the glass overhangs the module by only 1.0-1.2, too little to print a ledge under.)
SINK     = 0.2     # FLUSH: glass this far below the face, so print tolerance never leaves it proud
TAPE_T   = 0.2     # FLUSH: tape between clip and module back (touchscreen repair tape is about 0.2)
LIP      = 1.5     # not FLUSH: the frame overlaps the glass's black border by this much, top and bottom
LIP_X    = 5.7     # ...and at the sides, where the black is 4 mm wider: leaves about 3 mm of black all round
LIP_T    = 0.8     # ...and is this thick over it: glass 0.8 below the face, the clips press it onto the lip
EDGE     = 0.4     # FLUSH: small bevel on the frame's edge around the glass
CRUSH    = 0.15    # crush ribs on the pocket walls squash this much against the glass edge: grip without tape
GLASS_T  = 2.2     # cover + touch glass (calipers); the ribs grip only this, the LCD module is 1.1 smaller a side
TOP_M    = 8.1     # frame above the pocket (was 9.6): as thin as the corner screws allow, to match the sides
BOT_M    = TOP_M   # same margin under the pocket as above it: room for clip and corner bosses
SIDE_M   = 1.0     # extra frame each side of the pocket, to match the top; more would not fit the printer's bed
CLIP_BOSS = 6.4    # clip posts, slimmer than the corner ones so they sit closer to the screen
BACK_A   = 20.0    # back wall leans forward from vertical
DRV_T    = 9.0 - SG_T   # glass front to the top of the driver board is 9.0, calipers 5 Dec
DRV_X    = (-SG_W / 2 + 54.0, SG_W / 2 - 43.0)   # its ends, from the glass ends (measured)

# ------------------------------------------------------------- derived layout
TILT = 90.0 - FACE_DEG
W = SG_W + 2 * FIT + 2 * WALL + 2 * SIDE_M          # 215.9; the bed takes 216
POCKET_W, POCKET_H = SG_W + 2 * FIT, SG_H + 2 * FIT
H = POCKET_H + TOP_M + BOT_M
POCKET_CY = H / 2 - TOP_M - POCKET_H / 2
pocket_top, pocket_bot = POCKET_CY + POCKET_H / 2, POCKET_CY - POCKET_H / 2
face_back = D - FT
glass_front = D - (SINK if FLUSH else LIP_T)
screen_back = glass_front - ACR_T - SG_T
# FLUSH: posts end exactly where the clip, through the tape, meets the module back. Not FLUSH: they stop
# CLIP_GAP short, so the screws pull the clips onto the module and the module onto the lip.
boss_end = screen_back - TAPE_T if FLUSH else screen_back + CLIP_GAP
CLIP_X = [-(SG_W / 2 - 30), (SG_W / 2 - 30)]
CLIP_OUT = CLIP_BOSS / 2 + 0.1
CLIP_Y = [pocket_top + CLIP_OUT, pocket_bot - CLIP_OUT]
CORNER_DX, CORNER_DY = 6.5, 4.6   # corner screws in from the frame's side and top/bottom edges
CORNER = [(sx * (W / 2 - CORNER_DX), sy * (H / 2 - CORNER_DY)) for sx in (-1, 1) for sy in (-1, 1)]
assert LIP_X + 1.0 < (SG_W - AA_W) / 2 and LIP + 1.0 < (SG_H - AA_H) / 2, "lip would cover the lit area"
assert H / 2 - CORNER_DY - BOSS / 2 >= pocket_top - 0.05, "corner bosses would cut into the screen pocket"

# --------------------------------------------------------------- front frame
def front_frame():
    outer, inner = rrect(W, H, R), rrect(W - 2 * WALL, H - 2 * WALL, R - WALL)
    body = slab(outer, 0, D) - slab(inner, 0, face_back)
    for y in (pocket_top + 0.8, pocket_bot - 0.8):                 # locating ribs, as before
        body += slab(CrossSection.square((POCKET_W, 1.6), center=True).translate((0, y)),
                     screen_back + 1.0, face_back)
    for x in CLIP_X:
        for y in CLIP_Y:
            body += cyl(CLIP_BOSS, boss_end, face_back, x, y)
    for (x, y) in CORNER:
        body += cyl(BOSS, 0, face_back, x, y)
    pocket = CrossSection.square((POCKET_W, POCKET_H), center=True)
    if FLUSH:                                                        # the pocket opens straight through the face
        body -= slab(pocket.translate((0, POCKET_CY)), screen_back - 1, D + 0.01)
        body -= pocket.extrude(EDGE + 0.01, scale_top=((POCKET_W + 2 * EDGE) / POCKET_W, (POCKET_H + 2 * EDGE) / POCKET_H)) \
                      .translate((0, POCKET_CY, D - EDGE))
    else:
        ww, wh = SG_W - 2 * LIP_X, SG_H - 2 * LIP                   # opening: an even black border round the lit area
        win = rrect(ww, wh, 1.5)                                     # 45 deg bevel through the lip, for swipes
        body -= win.extrude(LIP_T + 0.02, scale_top=((ww + 2 * LIP_T) / ww, (wh + 2 * LIP_T) / wh)) \
                   .translate((0, POCKET_CY, glass_front - 0.01))
        body -= slab(pocket.translate((0, POCKET_CY)), screen_back - 1, glass_front)
    for x in CLIP_X:
        for y in CLIP_Y:
            body -= cyl(PILOT, boss_end - 1, face_back, x, y)   # 4.2 deep: M3 x 8 through clip and clamp gap
            reach = CLIP_OUT + CLIP_BACK + 0.2                   # the clip's tail, let into the wall (1.4 left)
            body -= slab(CrossSection.square((12.8, reach), center=True).translate(
                (x, (pocket_top + reach / 2) if y > 0 else (pocket_bot - reach / 2))), -1, screen_back + 0.3)
    for (x, y) in CORNER:
        body -= cyl(PILOT, -1, face_back - 0.8, x, y)
    return body + crush_ribs() if FLUSH else body   # with the lip, the clips clamp the glass; ribs only got in the way

def crush_ribs():
    """Triangular ribs standing FIT + CRUSH out of the pocket walls, over the glass's edge only, with a 1 mm
    lead-in at the back (the screen goes in from behind). They stop 0.3 short of the glass face, out of sight."""
    h = FIT + CRUSH
    tri = CrossSection([[(0, -0.6), (0, 0.6), (-h, 0)]])          # wall at x = 0, pointing into the pocket (-x)
    z0, z1 = glass_front - GLASS_T, glass_front - 0.3
    rib = tri.extrude(z1 - z0) + tri.extrude(1.0, scale_top=(0.01, 0.01)).mirror((0, 0, 1))
    rib = rib.translate((0, 0, z0))
    out = None
    for ang, (x, y) in ([(0, (POCKET_W / 2, POCKET_CY)), (180, (-POCKET_W / 2, POCKET_CY))] +
                        [(90, (x, pocket_top)) for x in (-70, 0, 70)] +
                        [(270, (x, pocket_bot)) for x in (-70, 0, 70)]):
        r = rib.rotate((0, 0, ang)).translate((x, y, 0))
        out = r if out is None else out + r
    return out

CLIP_L, CLIP_BACK = 13.0, 3.2   # clip plate length, and how far it reaches past its screw away from the screen
def clip():
    """12 x 13 x 3 plate, screw near one end: short enough on the wall side to miss the frame's wall."""
    c = slab(rrect(12.0, CLIP_L, 2.0), 0, 3.0)
    return c - cyl(CLEAR, -1, 4, 0, CLIP_L / 2 - CLIP_BACK)

def clips_in_place():
    m = None
    for x in CLIP_X:
        for y in CLIP_Y:
            c = clip().translate((0, -(CLIP_L / 2 - CLIP_BACK), 0))      # screw at the origin
            seat = boss_end if FLUSH else screen_back       # with the lip the clip bears on the module, short of its post
            c = (c if y > 0 else c.rotate((0, 0, 180))).translate((x, y, seat - 3.0))
            m = c if m is None else m + c
    return m

def screen_and_board():
    """What sits in the pocket, for the collision checks: glass module + driver board behind it."""
    glass = slab(CrossSection.square((SG_W, SG_H), center=True).translate((0, POCKET_CY)), screen_back, glass_front - ACR_T)
    board = slab(CrossSection.square((DRV_X[1] - DRV_X[0], SG_H - 10), center=True)
                 .translate(((DRV_X[0] + DRV_X[1]) / 2, POCKET_CY)), screen_back - DRV_T, screen_back)
    return glass + board

# ---------------------------------------------------------------- the wedge shell
_s, _c = math.sin(math.radians(TILT)), math.cos(math.radians(TILT))
BIG = 1000.0

def to_world(m):
    """Panel frame (face at z = D, back edge at z = 0, y up the face) -> world: x right,
    yw toward the back, zw up, desk at zw = 0, the frame's back-bottom edge at yw = 0."""
    return m.transform([[1, 0, 0, 0], [0, _s, -_c, H / 2 * _s], [0, _c, _s, H / 2 * _c]])

def above(zw):
    return Manifold.cube((BIG, BIG, BIG)).translate((-BIG / 2, -BIG / 2, zw))

def before_back(base_d, inset):
    """In front of the back wall: vertical up to KNEE (the USB-C comes straight out there), leaning
    BACK_A forward above it."""
    a = math.radians(BACK_A)
    lean = Manifold.cube((BIG, BIG, BIG)).translate((-BIG / 2, -BIG, -BIG / 2)).rotate((BACK_A, 0, 0))
    lean = lean.translate((0, base_d - inset * math.cos(a), KNEE - inset * math.sin(a)))
    return lean ^ Manifold.cube((BIG, BIG, BIG)).translate((-BIG / 2, base_d - inset - BIG, -BIG / 2))

NANO_TALL = 1.6 + 13.5      # board + tallest part, as in mr1_parts.py
KNEE = SHELL_T + NANO_UP + NANO_TALL + 2.0   # back wall vertical to here: clears the whole board
USB_GAP = 0.2               # board's USB-C edge to the wall's inside face
PORT_T  = 0.8               # back wall thinned to this behind the board: socket face 0.5-1.0 inside the outer
                            # surface (USB-C plugs stick out ~6.6 and want the socket within ~1 mm of where
                            # their body stops), so the slot can hug the socket and a plug body stops outside
USB_LEAD = 0.5              # 45 deg bevel round the slot's outer edge: guides a blind plug, seats its rounded nose
USB_SLOT = (9.6, 4.0)       # slot around the USB-C receptacle (8.94 x 3.26) with ~0.3 a side
RISER_D  = 6.0              # printed-in risers under the NANO's corner holes (were loose glued spacers)
BTN_KEEP = 8.5              # wall kept round the USB-C slot, each side of its centre
BTN_H    = 1.6 + 4.5        # window height from the board's underside: board + the buttons on it, with air
def nano_box(x0, y0):
    return Manifold.cube((NANO, NANO, NANO_TALL)).translate((x0, y0, SHELL_T + NANO_UP))

NANO_X0 = 45.0
def place_nano():
    """Slide the NANO back until it clears the frame, the glass and the driver board."""
    keep_out = to_world(front_frame() + screen_and_board() + slab(rrect(W, H, R), -0.5, D))
    for y0 in np.arange(4.0, 80.0, 0.5):
        if (keep_out ^ nano_box(NANO_X0, y0)).volume() < 0.01:
            return float(y0) + 2.0                                    # 2 mm of air
    sys.exit("no room for the NANO")

def wedge_shell(base_d, nano_y0):
    outer_cs, inner_cs = rrect(W, H, R), rrect(W - 2 * WALL, H - 2 * WALL, R - WALL)
    outer = to_world(slab(outer_cs, -300, 0)) ^ above(0) ^ before_back(base_d, 0)
    cavity = to_world(slab(inner_cs, -300, 1)) ^ above(SHELL_T) ^ before_back(base_d, SHELL_T)
    body = outer - cavity
    # tongue into the frame's back opening: sides, top and bottom, clear of all bosses
    ring_out = rrect(W - 2 * WALL - 2 * TONGUE_FIT, H - 2 * WALL - 2 * TONGUE_FIT, R - WALL - TONGUE_FIT)
    ring_in = rrect(W - 2 * WALL - 2 * (TONGUE_FIT + TONGUE_T), H - 2 * WALL - 2 * (TONGUE_FIT + TONGUE_T), 1.0)
    side_h = 2 * (H / 2 - CORNER_DY - BOSS / 2 - 2.0)
    span = 2 * (CLIP_X[1] - BOSS / 2 - 2.0)
    keep = (CrossSection.square((20, side_h), center=True).translate((W / 2, 0))
            + CrossSection.square((20, side_h), center=True).translate((-W / 2, 0))
            + CrossSection.square((span, 20), center=True).translate((0, H / 2))
            + CrossSection.square((span, 20), center=True).translate((0, -H / 2)))
    body += to_world(slab((ring_out - ring_in) ^ keep, 0, TONGUE_L) + slab((inner_cs - ring_in) ^ keep, -3, 0))
    for (x, y) in CORNER:                                           # screw columns into the corner bosses
        sq = CrossSection.square((49, 49), center=True).translate((x + math.copysign(20, x), y + math.copysign(20, y)))
        body += to_world(slab(sq ^ outer_cs, -300, 0)) ^ outer
    bar_x0, bar_y0 = -94.0, base_d - SHELL_T - 1.0 - BAR[1]          # 1 mm off the vertical part of the wall
    for x0 in (bar_x0 - 2.3, bar_x0 + BAR[0] + 0.3):                 # fins that locate the steel bar
        body += Manifold.cube((2.0, BAR[1] + 4, SHELL_T + 8.0)).translate((x0, bar_y0 - 2, 0)) ^ outer
    for (x, y) in CORNER:
        body -= to_world(cyl(CLEAR, -SEAT, 1, x, y) + cyl(HEAD_D, -300, -SEAT, x, y))
    for dx in (0, NANO_HOLE):                                      # risers: the board's USB-C level with its slot
        for dy in (0, NANO_HOLE):                                  # M2.5 x 5 down through the board cuts its own thread
            x, y = NANO_X0 + 2.45 + dx, nano_y0 + 2.45 + dy
            body += cyl(RISER_D, SHELL_T - 0.01, SHELL_T + NANO_UP, x, y)
            body -= cyl(NANO_PILOT, SHELL_T + NANO_UP - 4.0, SHELL_T + NANO_UP + 1, x, y)
    usb_zc = SHELL_T + NANO_UP + 1.6 + 1.63                         # receptacle centre: on top of the board
    body -= Manifold.cube((NANO + 1.0, SHELL_T - PORT_T + 0.01, KNEE - 1.0 - SHELL_T + 0.01)) \
                .translate((NANO_X0 - 0.5, base_d - SHELL_T - 0.01, SHELL_T))   # thin the wall behind the board
    slot = rrect(*USB_SLOT, USB_SLOT[1] / 2 - 0.2)
    sw, sh = USB_SLOT
    lead = slot.extrude(USB_LEAD + 0.01, scale_top=((sw + 2 * USB_LEAD) / sw, (sh + 2 * USB_LEAD) / sh))
    for cut in (slot.extrude(60).translate((0, 0, -60 + base_d - USB_LEAD + 0.01)), lead.translate((0, 0, base_d - USB_LEAD))):
        body -= cut.rotate((-90, 0, 0)).translate((NANO_X0 + NANO / 2, 0, usb_zc))    # extrusion z -> world y
    bz = SHELL_T + NANO_UP                                           # BOOT and RESET sit on the USB-C edge and stood
    for x0, x1 in ((NANO_X0 + 1.0, NANO_X0 + NANO / 2 - BTN_KEEP),  # against the wall: open it either side of the
                   (NANO_X0 + NANO / 2 + BTN_KEEP, NANO_X0 + NANO - 1.0)):   # socket, so they clear and can be pressed from behind
        body -= Manifold.cube((x1 - x0, SHELL_T + 2, BTN_H)).translate((x0, base_d - SHELL_T - 1, bz))
    for sx in (-1, 1):
        for yw in (12.0, base_d - 10.0):
            body -= cyl(FOOT_D, -1, FOOT_DEPTH, sx * 80.0, yw)
    return body, Manifold.cube(BAR).translate((bar_x0, bar_y0, SHELL_T))

# ------------------------------------------------------------- print + checks
def lay(m, rot):
    m = m.rotate(rot)
    (x0, y0, z0, x1, y1, z1) = m.bounding_box()
    return m.translate((-(x0 + x1) / 2, -(y0 + y1) / 2, -z0))

def overhang_area(m, limit=45.0):
    """Area of faces steeper than limit from vertical that face down, off the bed."""
    mesh = m.to_mesh()
    v = np.asarray(mesh.vert_properties)[:, :3]
    t = v[np.asarray(mesh.tri_verts)]
    n = np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0])
    a = np.linalg.norm(n, axis=1) / 2
    nz = n[:, 2] / np.maximum(2 * a, 1e-12)
    off_bed = t[:, :, 2].mean(axis=1) > 0.3   # by centre: a ramp rising from the bed still hangs (the 5 Dec shell frayed)
    return float(a[(nz < -math.cos(math.radians(limit))) & off_bed].sum())

def side_png(parts, path):
    """Section through x = 0 (and x = 70, through the NANO), drawn to scale."""
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    fig, axes = plt.subplots(1, 2, figsize=(11, 4.6))
    for ax, xc in zip(axes, (0.0, NANO_X0 + NANO / 2)):
        for m, col in parts:
            cs = m.rotate((0, 90, 0)).slice(-xc)     # rotate so world x becomes -z, then cut
            for poly in cs.to_polygons():
                p = np.asarray(poly)
                ax.fill(-p[:, 1] * 0 + p[:, 1], p[:, 0], color=col, lw=0.6, ec="k") if False else \
                    ax.fill(p[:, 1], p[:, 0], fc=col, ec="k", lw=0.6)
        ax.axhline(0, color="#888", lw=0.8)
        ax.set_aspect("equal"); ax.set_title(f"section at x = {xc:.0f} mm"); ax.set_xlabel("depth, mm"); ax.set_ylabel("height, mm")
        ax.invert_xaxis()
    fig.tight_layout(); fig.savefig(path, dpi=130); plt.close(fig)

if __name__ == "__main__":
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "out")
    os.makedirs(out, exist_ok=True)
    frame = front_frame()
    nano_y0 = place_nano()
    # 8 mm from the board's USB edge to the wall, as before, measured at the board's top since the wall leans in
    base_d = nano_y0 + NANO + USB_GAP + PORT_T      # the USB-C edge sits against the thinned wall, socket in its slot
    shell, bar = wedge_shell(base_d, nano_y0)
    frame_w, scr_w = to_world(frame), to_world(screen_and_board())
    nano_w = nano_box(NANO_X0, nano_y0)
    clips_w = to_world(clips_in_place())
    for what, a, b in (("frame", shell, frame_w), ("screen + driver board", shell, scr_w), ("NANO", shell, nano_w),
                       ("ballast bar", shell, bar), ("clips", shell, clips_w), ("clips vs frame", frame_w, clips_w), ("clips vs screen", scr_w, clips_w), ("NANO vs screen", nano_w, scr_w), ("NANO vs bar", nano_w, bar)):
        v = (a ^ b).volume()
        assert v < 1.0, f"collision: {what}: {v:.1f} mm3"
    # print orientation: try the shell on each big face, keep the one with the least overhang
    cands = {"back wall down": (-90 - BACK_A, 0, 0), "vertical back down": (-90, 0, 0), "floor down": (0, 0, 0), "open side down": (90 + TILT, 0, 0)}
    best = None
    for name, rot in cands.items():
        m = lay(shell, rot)
        (x0, y0, z0, x1, y1, z1) = m.bounding_box()
        fits = x1 - x0 <= BED - 4 and y1 - y0 <= BED - 4 and z1 <= 220 - 4
        oh = overhang_area(m)
        print(f"  shell {name:15s} {x1-x0:6.1f} x {y1-y0:6.1f} x {z1:6.1f}  overhang {oh:7.0f} mm2  {'fits' if fits else 'TOO BIG'}")
        if fits and (best is None or oh < best[1]):
            best = (name, oh, m)
    assert best, "shell fits the bed in no orientation"
    # fit test: the frame's right 45 mm (one end of the pocket, two clip posts, two corner screws), ~30 min to print
    test = frame ^ Manifold.cube((50, H + 2, D + 2)).translate((W / 2 - 45, -H / 2 - 1, -1))
    parts = {"mr1w_front_frame.stl": lay(frame, (180, 0, 0)), "mr1w_shell.stl": best[2],
             "mr1w_fit_test.stl": lay(test, (180, 0, 0)), "mr1w_screen_clip.stl": lay(clip(), (0, 0, 0))}
    for name, m in parts.items():
        (x0, y0, z0, x1, y1, z1) = m.bounding_box()
        print(f"{name:22s} {x1-x0:6.1f} x {y1-y0:6.1f} x {z1-z0:5.1f} mm  {write_stl(m, os.path.join(out, name)):6d} tris  genus {m.genus()}")
    print(f"shell printed {best[0]}; overhang {best[1]:.0f} mm2 needs support or bridging")
    (x0, y0, z0, x1, y1, z1) = (shell + frame_w).bounding_box()
    print(f"face {FACE_DEG:.0f} deg from desk; frame {W:.1f} x {H:.2f} x {D}; footprint {x1-x0:.1f} wide x {y1-y0:.1f} deep, {z1:.1f} tall")
    print(f"NANO front edge {nano_y0:.1f} mm behind the frame's back-bottom edge; back wall foot at {base_d:.1f}")
    side_png([(shell, "#c9c4b8"), (frame_w, "#55575c"), (scr_w, "#111111"), (nano_w, "#3f8f6b"), (bar, "#8a8f96")],
             os.path.join(out, "mr1w_side.png"))
