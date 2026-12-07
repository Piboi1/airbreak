"""Part studio with only the V6-B housing (our hinge design) and 4 fins = friend's V5 fin shape + our hinge root (gusset, pad, tail lock), open 90 deg.
About 10 Onshape requests.
RUN ONCE: running it again adds a second set of features to the same tab. The "Keep only housing and fins" custom feature errors in a part
studio (it works in a FeatureScript evaluation); the tab instead uses a built-in "Delete part" feature listing the 47 other parts
(added by hand on 2026-12-07)."""
import sys, pickle
sys.path.insert(0, '.')
import run, osapi, geom
d = run.ids(); did, wid = d['did'], d['wid']; W = run.S
def b(pid, v): return {"btType": "BTMParameterBoolean-144", "value": bool(v), "parameterId": pid}
run.upload_fs('../fs/airbrake_v1_v2.fs')
specs = osapi.fs_specs(did, wid, d['fs1']); print('specs', [s.get('featureType') for s in specs.get('featureSpecs', [])])
el = [e for e in osapi.get(f"/documents/d/{did}/w/{wid}/elements", params={"elementId": d['fs1']}) if e['id'] == d['fs1']][0]
mv = el['microversionId']
eid = d.get('ps_ff') or osapi.new_element(did, wid, 'partstudio', 'V6-B housing + friend V5 fins (our hinge root), open 90 deg'); d['ps_ff'] = eid; run.save(d)
p = run.params(mode=5, compact=True, opening=90, release=65, button=4.5) + [b('v6', False), b('headfix', False), b('thinfin', False), b('noribs', True)]
osapi.add_feature(did, wid, eid, 'modularBrake', 'V5 module, ribless fins, open 90', d['fs1'], mv, p)
osapi.add_feature(did, wid, eid, 'keepHousingFins', 'Keep only housing and fins', d['fs1'], mv, [])
st, f = osapi.feature_states(did, wid, eid)
print({k: v.get('featureStatus') for k, v in st.items() if v.get('featureStatus') != 'OK'} or 'all features OK')
parts = geom.fetch_parts(did, wid, eid); pickle.dump(parts, open(W / 'ps_ff.pkl', 'wb'))
for _, (n, m) in sorted(parts.items(), key=lambda x: x[1][0]): print('   %-80s %7.0f mm3' % (n[:80], m.volume))
print('calls', osapi.calls_made())
