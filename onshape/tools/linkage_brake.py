"""V8 concept: Lafayette-style linkage airbrake at BT80 size (offline model, no Onshape).
Servo inside the body, output UP, drives a hub; 4 links push 4 flap levers; flaps hinge on a tangential axis at the TOP of each
window and swing their lower edge out. Fully open = link and hub arm in line (over-centre): air load on the flaps goes straight
into the hub axle, not into the servo. z up = nose. Units mm."""
import numpy as np, trimesh, json, sys
from shapely.geometry import Polygon
U = lambda ms: trimesh.boolean.union(ms, engine='manifold')
D = lambda a, b: trimesh.boolean.difference([a, b], engine='manifold')
X = lambda a, b: trimesh.boolean.intersection([a, b], engine='manifold')

# ---------------- parameters
R_OUT, R_IN = 32.2, 29.5            # printed body (inside the BT80 tube R32.51)
Z_BOT, Z_TOP = 0.0, 66.0            # body
WIN_HALF, WIN_Z0, WIN_Z1 = 29.0, 11.0, 63.6     # flap windows (deg half-width, z)
HX, HZ = 28.6, 60.0                 # hinge axis (radius, height), tangential
FLAP_HALF, FLAP_Z0, FLAP_T = 27.5, 12.0, 2.3    # flap shell: +-27.5 deg, from z 12 up to the hinge, 2.3 thick (R29.9..32.2)
LEVER = np.array([-9.0, -12.0])     # lever tip relative to the hinge (dR, dz), closed: pushes 12 mm below the hinge
OPEN = 40.0                         # flap opening angle (deg)
HUB_R = 9.0                         # hub pin radius (9 = smallest that keeps the links in one flat layer)
LINK_T = 2.4                        # link thickness; link mid-plane = lever-tip height when closed
LAYER = 0.0                         # one flat layer (with HUB_R 9 the links clear each other)
SERVO_TRAVEL = None                 # computed
SDZ = None                          # servo / ledge / hub-socket shift, follows the link plane (computed)

def rot_lever(delta):               # lever tip (R, z) at flap angle delta (outward = -rotation about +y)
    b = np.radians(-delta); c, s = np.cos(b), np.sin(b)
    dx, dz = LEVER
    return np.array([HX + dx * c + dz * s, HZ - dx * s + dz * c])

A_open, A_closed = rot_lever(OPEN), rot_lever(0)
LINK = A_open[0] - HUB_R            # over-centre at full open: hub pin, link and lever tip in line
def psi_for(Ar):                    # angle between hub arm and lever-tip direction for a lever tip at radius Ar
    c = (Ar**2 - HUB_R**2 - LINK**2) / (2 * HUB_R * LINK)
    return np.degrees(np.arccos(np.clip(c, -1, 1)))
def gamma(Ar, psi):                 # angle of the hub pin as seen from the centre, relative to the fin azimuth
    # A at angle 0 (radius Ar); pin P = HUB_R*(cos g, sin g) with |A-P| = LINK; choose the branch g = -(angle) (servo turns +)
    c = (Ar**2 + HUB_R**2 - LINK**2) / (2 * Ar * HUB_R)
    return -np.degrees(np.arccos(np.clip(c, -1, 1)))
def delta_for_hub(h):               # flap angle for hub angle h (0 = closed); solve by bisection on delta
    g0 = gamma(A_closed[0], 0)
    target = g0 + h
    lo, hi = 0.0, OPEN
    f = lambda d: gamma(rot_lever(d)[0], 0) - target
    if f(hi) < 0: return OPEN
    for _ in range(60):
        m = (lo + hi) / 2
        if (f(m) > 0) == (f(lo) > 0): lo = m
        else: hi = m
    return (lo + hi) / 2
SERVO_TRAVEL = gamma(A_open[0], 0) - gamma(A_closed[0], 0)
SDZ = A_closed[1] - 55.0            # the servo stack was laid out for a link plane at z 55

# ---------------- geometry helpers
def ext(poly, z0, z1):
    m = trimesh.creation.extrude_polygon(Polygon(poly), z1 - z0); m.apply_translation([0, 0, z0]); return m
def sector(ri, ro, half, z0, z1, a0=0.0, n=96):
    t = np.radians(np.linspace(a0 - half, a0 + half, n))
    return ext([(ro*np.cos(x), ro*np.sin(x)) for x in t] + [(ri*np.cos(x), ri*np.sin(x)) for x in t[::-1]], z0, z1)
def box(x0, x1, y0, y1, z0, z1):
    b = trimesh.creation.box([x1-x0, y1-y0, z1-z0]); b.apply_translation([(x0+x1)/2, (y0+y1)/2, (z0+z1)/2]); return b
def cyl(r, z0, z1, x=0, y=0, n=64):
    c = trimesh.creation.cylinder(radius=r, height=z1-z0, sections=n); c.apply_translation([x, y, (z0+z1)/2]); return c
def ycyl(r, y0, y1, x, z, n=48):
    c = trimesh.creation.cylinder(radius=r, height=y1-y0, sections=n)
    c.apply_transform(trimesh.transformations.rotation_matrix(np.pi/2, [1, 0, 0])); c.apply_translation([x, (y0+y1)/2, z]); return c
def tube(ro, ri, z0, z1): return D(cyl(ro, z0, z1, n=192), cyl(ri, z0 - 1, z1 + 1, n=192))
def Rz(m, a): m = m.copy(); m.apply_transform(trimesh.transformations.rotation_matrix(np.radians(a), [0, 0, 1])); return m

BARREL_R, BARREL_HALF = 3.0, 5.5    # flap hinge barrel (between two housing ears)
EAR_Y = (5.8, 9.5)                  # housing ears, both sides
PIN_R = 1.7                         # M3 clearance

def flap_closed():
    shell = sector(R_OUT - FLAP_T, R_OUT, FLAP_HALF, FLAP_Z0, HZ - 1.0)
    barrel = ycyl(BARREL_R, -BARREL_HALF, BARREL_HALF, HX, HZ)
    web = box(HX - 2.4, R_OUT - 0.3, -BARREL_HALF, BARREL_HALF, HZ - 6, HZ)        # barrel to shell
    tip = np.array([HX + LEVER[0], HZ + LEVER[1]])
    top = tip[1] - LINK_T / 2 - 2.6                                                     # lever ends under the link end
    lever = U([box(tip[0] - 2.6, HX + 2.0, -3.0, 3.0, top - 3.2, top),                  # foot under the link end
               box(HX - 0.8, HX + 2.0, -3.0, 3.0, top - 3.2, HZ)])                      # arm from the barrel down to the foot
    f = U([shell, barrel, web, lever])
    # notches for the housing ears: remove every place an ear (+0.4 mm) occupies, seen from the flap, over the whole 0..OPEN swing
    sweep = []
    for d in np.linspace(0, OPEN, 9):
        for sgn in (1, -1):
            y0, y1 = sorted((sgn * (EAR_Y[0] - 0.4), sgn * (EAR_Y[1] + 0.4)))
            e = box(HX - 5.0, R_IN + 0.3, y0, y1, HZ - 4.4, HZ + 8)
            e.apply_transform(trimesh.transformations.rotation_matrix(np.radians(d), [0, 1, 0], point=[HX, 0, HZ]))   # inverse of the flap rotation
            sweep.append(e)
    f = D(f, U(sweep))
    f = D(f, ycyl(PIN_R, -12, 12, HX, HZ))                                              # hinge bolt
    f = D(f, cyl(0.85, top - 3.5, top + 0.1, tip[0], 0))                                # M2 pilot for the link pin / ball stud (vertical)
    return f

def housing():
    h = tube(R_OUT, R_IN, Z_BOT, Z_TOP)
    for k in range(4):
        h = D(h, sector(R_IN - 1, R_OUT + 1, WIN_HALF, WIN_Z0, WIN_Z1, a0=90 * k))
    parts = [h]
    for k in range(4):
        for s in (1, -1):
            y0, y1 = sorted((s * EAR_Y[0], s * EAR_Y[1]))
            ear = U([box(HX - 4.6, R_IN - 0.1, y0, y1, HZ - 4.0, Z_TOP - 2), D(ycyl(3.6, y0, y1, HX, HZ), box(R_IN - 0.1, 40, y0 - 1, y1 + 1, 50, 70))])   # inside the wall, clear of the flap shell (R29.9+)
            parts.append(Rz(ear, 90 * k))
        # stop: a small lug under the lever limits closing at 0 deg (flap flush)
    # servo mount: two ledges across the bore (SG90 tabs on top, output up), servo body z 22..45
    for x0, x1 in ((-29.6, -17.0), (8.0, 29.6)):          # along the 45 deg diagonal: the ledges land on the posts between windows
        parts.append(Rz(box(x0, x1, -6, 6, 36.0 + SDZ, 39.0 + SDZ), 45))
    # top ring (stiffens the window tops, carries the 4 radial M3 bolts to the tube) and bottom ring
    parts += [tube(R_OUT, R_IN - 2.5, WIN_Z1, Z_TOP), tube(R_OUT, R_IN - 2.5, Z_BOT, Z_BOT + 4)]
    h = U(parts)
    for k in range(4):   # hinge bolt holes and nut pockets (tangential M3x20)
        h = D(h, Rz(ycyl(PIN_R, -10.5, 10.5, HX, HZ), 90 * k))
        h = D(h, Rz(box(HX - 3.2, HX + 3.2, 7.4, 9.9, HZ - 3.2, HZ + 3.2), 90 * k))   # nut slot on +y ear
    for k in range(4):   # radial M3 bolts through the tube: top ring at z 63, bottom ring at z 2
        for z in (Z_TOP - 1.75, Z_BOT + 2):
            a = np.radians(45 + 90 * k)
            c = trimesh.creation.cylinder(radius=PIN_R, height=10, sections=24)
            c.apply_transform(trimesh.transformations.rotation_matrix(np.pi/2, [0, 1, 0])); c.apply_translation([28.5, 0, z])
            h = D(h, Rz(c, 45 + 90 * k))
    for x in (-18.8, 9.3):           # servo screw pilots in the ledges (M2)
        h = D(h, Rz(cyl(0.85, 35 + SDZ, 39.5 + SDZ, x, 0), 45))
    return h

def servo():   # SG90 body under the hub, shaft on the axis: body x -16.0..6.5 (output near one end), tabs at z 39..41.5 resting on the ledges
    body = box(-16.0, 6.5, -6.1, 6.1, 16.5 + SDZ, 39.0 + SDZ); tabs = box(-21.0, 11.5, -5.9, 5.9, 39.0 + SDZ, 41.5 + SDZ)
    boss = cyl(5.9, 39.0 + SDZ, 43.5 + SDZ); spline = cyl(2.4, 43.5 + SDZ, 47.3 + SDZ)
    return Rz(U([body, tabs, boss, spline]), 45)

def hub(h):
    zt = A_closed[1] - LINK_T / 2 - 1.3                                 # hub disc top sits just under the links
    disc = cyl(HUB_R + 3.0, zt - 3.0, zt)
    socket = D(cyl(4.5, 43.6 + SDZ, zt - 2.9), cyl(2.5, 43.0 + SDZ, zt))           # sleeve over the servo spline (horn pressed inside)
    m = U([disc, socket])
    m = D(m, cyl(1.2, zt - 4, zt + 1))                                  # horn screw
    g = gamma(A_closed[0], 0) + h
    for k in range(4):
        a = np.radians(90 * k + g)
        m = D(m, cyl(0.85, zt - 3.5, zt + 1, HUB_R * np.cos(a), HUB_R * np.sin(a)))
    return m

def link(k, h, d):
    a = np.radians(90 * k)
    tip = rot_lever(d); A = np.array([tip[0] * np.cos(a), tip[0] * np.sin(a), tip[1] + LAYER * (k % 2)])
    g = np.radians(90 * k + gamma(A_closed[0], 0) + h)
    P = np.array([HUB_R * np.cos(g), HUB_R * np.sin(g), A_closed[1] + LAYER * (k % 2)])
    v = A - P; L = np.linalg.norm(v)
    bar = trimesh.creation.box([L, 4.0, LINK_T]); bar.apply_translation([L / 2, 0, 0])
    ends = [cyl(2.6, -LINK_T/2, LINK_T/2), cyl(2.6, -LINK_T/2, LINK_T/2, x=L)]
    m = U([bar] + ends); m = D(m, cyl(1.1, -2, 2)); m = D(m, cyl(1.3, -2, 2, x=L))
    yaw = np.arctan2(v[1], v[0]); pitch = np.arctan2(v[2], np.hypot(v[0], v[1]))
    m.apply_transform(trimesh.transformations.rotation_matrix(-pitch, [0, 1, 0]))
    m.apply_transform(trimesh.transformations.rotation_matrix(yaw, [0, 0, 1])); m.apply_translation(P)
    return m, L

def flap_at(k, d, base):
    m = base.copy()
    m.apply_transform(trimesh.transformations.rotation_matrix(np.radians(-d), [0, 1, 0], point=[HX, 0, HZ]))
    return Rz(m, 90 * k)

def scene(h, base=None, H=None):
    d = delta_for_hub(h); base = base or flap_closed()
    parts = {'housing': H or housing(), 'servo': servo(), 'hub': hub(h)}
    for k in range(4):
        parts[f'flap{k}'] = flap_at(k, d, base); parts[f'link{k}'] = link(k, h, d)[0]
    return d, parts

if __name__ == '__main__':
    print('link length %.2f mm, hub pin radius %.1f, lever tip closed R %.2f z %.2f, open R %.2f z %.2f, servo travel %.1f deg'
          % (LINK, HUB_R, *A_closed, *A_open, SERVO_TRAVEL))
    base = flap_closed(); H = housing()
    out = {}
    for h in np.linspace(0, SERVO_TRAVEL, 7):
        d, P = scene(h, base, H)
        names = list(P); bad = []
        for i in range(len(names)):
            for j in range(i + 1, len(names)):
                a, b = P[names[i]], P[names[j]]
                if np.any(a.bounds[0] > b.bounds[1]) or np.any(b.bounds[0] > a.bounds[1]): continue
                v = X(a, b).volume
                if v > 0.2: bad.append((names[i], names[j], round(v, 1)))
        print('hub %5.1f deg -> flap %5.1f deg ; overlaps: %s' % (h, d, bad if bad else 'none'), flush=True)
    vols = {'housing': H.volume, 'flap': base.volume, 'hub': hub(0).volume, 'link': link(0, 0, 0)[0].volume}
    print({k: (round(v), round(v * 1.24e-3, 1)) for k, v in vols.items()})
