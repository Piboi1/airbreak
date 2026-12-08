# V9 = V6-B housing + friend's V5 fin on our hinge root + rotor + head cup for the MG90S (built 2026-12-08)

* Onshape: **V9-A** closed (`ps_v9`), **V9-B** open 90 deg / rotor 65 deg (`ps_v9b`); ids in `docs/weight/onshape_ids.json`. Build `tools/v9_onshape.py`, option toggles `tools/v9_set.py`.
* `modularBrake` mode 5 with: `noribs` (friend's fin shape: no spine/edge ribs; our hinge root: gusset, pad, tail lock), `headfix` (wide servo arms,
  thin ledge, no nut recess, cable slot beside the servo), `hingem2` OFF (M3x25 + M3 nut hinges), new `mg90s`.
* **MG90S option (nominal, from the usual datasheet drawing, NOT measured; the session could not reach any spec page):** case 2.6 mm taller
  below the tabs (case z 45.2..70.5), gear boss 0.9 and spline 1.5 mm shorter above them; the servo keeps its place under the ledges.
  The head floor, electronics pockets/rims, vents, USB/switch slots, head bolts, lid and the sleeve top move up 2.6 mm (`fz`); the horn
  rides 1.5 mm higher in the rotor slot (`hzh`). Head cup now z 51.9..90.9 (overall 2.6 mm longer); reference tube extended to z 102.6.
* Checks (offline on Onshape's meshes, both states): no printed part touches another; only the intended overlaps (horn on the spline, horn screw).
  Servo top 0.6 mm under the head floor; horn 0.6 mm from the rotor; servo boss 0.6 mm from the rotor.
* Fasteners (option `m25`, ON in V9, 2026-12-08): all **M2.5** - 12 radial M2.5x8 button head + M2.5 nuts (holes O2.9, hex pockets 5.2 AF), 4 hinge M2.5x25 + M2.5 nuts (holes O2.9, nut slot for 5.0 AF x 2.0); except the servo's own 2 tab screws and its horn screw.
* Lesson: a part name longer than about 200 characters makes the whole feature fail with no message; keep `label()` names short.
* To do: measure the real MG90S (tab height from the case top, hole spacing, shaft offset, boss/spline) and the horn, then adjust `mg90s` numbers.
