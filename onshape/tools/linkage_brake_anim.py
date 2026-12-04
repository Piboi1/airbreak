"""Animation + stills + STLs of the V8 linkage airbrake concept (linkage_brake.py)."""
import numpy as np, trimesh, matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from matplotlib import animation
from mpl_toolkits.mplot3d.art3d import Poly3DCollection
import linkage_brake as lb
OUT = '../docs/v8/'
base = lb.flap_closed(); H = lb.housing(); S = lb.servo()
def dec(m, n=1800):
    try: return m.simplify_quadric_decimation(face_count=min(n, len(m.faces)))
    except Exception: return m
Hd, Sd = dec(H, 3000), dec(S, 300)
COL = dict(housing='#c9d3dc', servo='#3b4048', hub='#2e8b57', flap='#e8b04a', link='#1f77b4')
TR = list(np.linspace(0, lb.SERVO_TRAVEL, 24)) + [lb.SERVO_TRAVEL] * 8 + list(np.linspace(lb.SERVO_TRAVEL, 0, 24)) + [0] * 8
fig = plt.figure(figsize=(16, 9), dpi=80)
ax3 = fig.add_axes([0.0, 0.05, 0.42, 0.88], projection='3d'); axp = fig.add_axes([0.43, 0.30, 0.28, 0.62]); axs = fig.add_axes([0.73, 0.30, 0.25, 0.62])
title = fig.text(0.02, 0.95, '', fontsize=15, weight='bold')
fig.text(0.43, 0.20, 'Servo inside the body (output up) turns the green hub 105 deg. Four links (two layers) push the flap levers 12 mm below the hinge;\n'
         'the flaps hinge at the TOP of each window and swing their lower edge out to 40 deg.\n'
         'At full open the hub arm and the link are in line (over-centre): air pushing the flaps shut\n'
         'goes straight into the hub axle, so the servo does not have to hold it.', fontsize=10, va='top')
fig.text(0.02, 0.015, 'V8 concept after the Lafayette Systems airbrake, sized for BT80 (66 mm). Offline model, not yet in Onshape.', fontsize=9, color='#555')
def poly(ax, m, c, a=1.0, lw=0.15):
    ax.add_collection3d(Poly3DCollection(m.triangles, facecolor=c, edgecolor='k', lw=lw, alpha=a))
def draw(i):
    h = TR[i]; d = lb.delta_for_hub(h)
    title.set_text(f'servo/hub {h:4.1f} deg  ->  flaps {d:4.1f} deg' + ('   (over-centre: locked open)' if abs(h - lb.SERVO_TRAVEL) < 0.1 else ''))
    ax3.cla(); poly(ax3, Hd, COL['housing'], 0.25, 0.05); poly(ax3, Sd, COL['servo'], 1)
    poly(ax3, dec(lb.hub(h), 400), COL['hub'])
    for k in range(4):
        poly(ax3, dec(lb.flap_at(k, d, base), 500), COL['flap']); poly(ax3, lb.link(k, h, d)[0], COL['link'])
    ax3.set_xlim(-45, 45); ax3.set_ylim(-45, 45); ax3.set_zlim(-5, 75); ax3.set_box_aspect((90, 90, 80)); ax3.view_init(28, -55); ax3.axis('off')
    # plan view at the link plane
    axp.cla(); axp.set_title('top view at the link level', fontsize=10)
    for k in range(4):
        tip = lb.rot_lever(d); a = np.radians(90 * k)
        g = np.radians(90 * k + lb.gamma(lb.A_closed[0], 0) + h)
        P = lb.HUB_R * np.array([np.cos(g), np.sin(g)]); A = tip[0] * np.array([np.cos(a), np.sin(a)])
        axp.plot([0, P[0]], [0, P[1]], color=COL['hub'], lw=5, solid_capstyle='round'); axp.plot([P[0], A[0]], [P[1], A[1]], color=COL['link'], lw=4, solid_capstyle='round')
        axp.plot(*A, 'o', color='#b8860b', ms=7)
        t = np.radians(np.linspace(90 * k - lb.FLAP_HALF, 90 * k + lb.FLAP_HALF, 30))
        # flap lower edge position in plan (swung out)
        lo = lb.HX + (lb.FLAP_Z0 - lb.HZ) * -np.sin(np.radians(d)) + (32.2 - lb.HX)
        axp.plot(lo * np.cos(t), lo * np.sin(t), color=COL['flap'], lw=3)
    tt = np.linspace(0, 2 * np.pi, 200)
    for r, c in ((32.2, '#888'), (29.5, '#bbb')): axp.plot(r * np.cos(tt), r * np.sin(tt), color=c, lw=1)
    axp.add_patch(plt.Circle((0, 0), lb.HUB_R + 3, fc=COL['hub'], alpha=.3))
    axp.set_xlim(-50, 50); axp.set_ylim(-50, 50); axp.set_aspect('equal'); axp.tick_params(labelsize=7)
    # side section through flap 0
    axs.cla(); axs.set_title('side section through one flap', fontsize=10)
    sec = lb.flap_at(0, d, base).section(plane_origin=[0, 0, 0], plane_normal=[0, 1, 0])
    if sec is not None:
        for e in sec.discrete: axs.fill(e[:, 0], e[:, 2], color=COL['flap'], ec='k', lw=.6)
    hs = H.section(plane_origin=[0, 0, 0], plane_normal=[0, 1, 0])
    for e in hs.discrete: axs.fill(e[:, 0], e[:, 2], color=COL['housing'], ec='k', lw=.5, alpha=.8)
    tip = lb.rot_lever(d); g = np.radians(lb.gamma(lb.A_closed[0], 0) + h)
    axs.plot([lb.HUB_R * np.cos(g), tip[0]], [tip[1], tip[1]], color=COL['link'], lw=4)
    axs.plot([32.51] * 2, [-5, 75], color='#8a6d3b', lw=2); axs.text(33, 70, 'BT80 tube', fontsize=7, color='#8a6d3b')
    axs.annotate('air', xy=(42, 40), xytext=(42, 65), arrowprops=dict(arrowstyle='->', color='#555'), fontsize=8, color='#555')
    axs.set_xlim(-5, 70); axs.set_ylim(-5, 75); axs.set_aspect('equal'); axs.tick_params(labelsize=7); axs.set_xlabel('R (mm)', fontsize=8)
    return []
ani = animation.FuncAnimation(fig, draw, frames=len(TR), interval=90)
ani.save(OUT + 'V8_linkage_simulation.mp4', writer=animation.FFMpegWriter(fps=12, bitrate=2400))
ani.save(OUT + 'V8_linkage_simulation.gif', writer=animation.PillowWriter(fps=12))
draw(0); fig.savefig(OUT + 'V8_closed.png', dpi=90); draw(30); fig.savefig(OUT + 'V8_open.png', dpi=90)
# STLs (closed and open assemblies, plus single parts)
for tag, h in (('closed', 0.0), ('open', lb.SERVO_TRAVEL)):
    d, P = lb.scene(h, base, H)
    trimesh.util.concatenate(list(P.values())).export(f'../exports/v8/V8_assembly_{tag}.stl')
H.export('../exports/v8/V8_housing.stl'); base.export('../exports/v8/V8_flap.stl'); lb.hub(0).export('../exports/v8/V8_hub.stl')
lb.link(0, 0, 0)[0].export('../exports/v8/V8_link_ref.stl')
print('done')
