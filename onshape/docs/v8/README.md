# V8: linkage airbrake (after the Lafayette Systems design), BT80 size

Servo inside the body (output up) turns a hub; 4 links push 4 flap levers; each flap hinges at the TOP of its window and swings its
lower edge out to **40 deg** (changed 2026-12-04 from 60: the links now push 12 mm below the hinge, the servo sits 7 mm lower and turns 105 deg; peak servo torque for the same flap load is about 32 % of the 60-deg version). At full open the hub arm and link are in line (over-centre), so air load on the flaps goes into the hub axle.

* Onshape: Feature Studio "V8 linkage airbrake (source)" (`fs_v8`), **V8-A** closed (`ps_v8`), **V8-B** open 40 deg (`ps_v8b`; the tab is still named "open 60 deg": rename it in the UI); ids in `docs/weight/onshape_ids.json`.
  Feature `linkageBrakeV8`, parameters: flap opening 0..60 deg, show references. No assembly yet (about 40 requests).
* Source: `fs/airbrake_v8_linkage.fs` (mirrors `tools/linkage_brake.py`, the offline model); build script `tools/v8_onshape.py`.
  Note: the feature namespace must use the feature studio's own microversion (element microversion), not the document microversion.
* Kinematics: link 20.4 mm, hub pin radius 9 mm (hub disc 24 mm), lever 15 mm (tip 9 mm in, 12 mm below the hinge), servo travel 82.1 deg for 0 -> 40 deg; all 4 links in one flat layer (closest 5.7 mm apart; 9 mm is the smallest hub radius for that). Peak servo torque about 48 % of the first (60-deg) V8. History: hub 7 mm needed two link layers (links crossed when closed), changed at the user's request. Update script `tools/v8_update.py` (in place, about 10 requests).
* Checks: no collisions at 7 positions offline, and none in Onshape's closed and open meshes (incl. the BT80 tube reference).
* Printed mass (solid PLA): housing 26.4 g, flaps 4 x 4.6 g, hub 1.7 g, links 4 x 0.3 g = about 48 g. Servo inside, so no head cup/lid.
* Hardware: 4 x M3x20 hinge bolts + nuts (tangential), 8 x M3x8 radial bolts + nuts (top and bottom rings), 4 x M2 bolts at the hub,
  4 x M2 ball links at the flap levers (bought RC parts), 2 x M2 servo screws.
* Open: no closed-position stop (servo holds closed; airflow pushes closed); no stress check yet; drag area at 40 deg about
  4 x 28.6 x 47 x sin40 = 3,450 mm2 (V5 fins at 90 deg: about 6,900 mm2).
