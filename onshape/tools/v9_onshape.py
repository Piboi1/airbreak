"""V9 = V6-B housing (M3 hinges) + friend's V5 fin shape on our hinge root + rotor + head cup adapted to the MG90S (nominal). Closed (V9-A) and open (V9-B).
About 12 requests. Safe to re-run: a part studio that already exists is not built again."""
import sys, pickle
sys.path.insert(0, '.')
import run, osapi, geom
d = run.ids(); did, wid = d['did'], d['wid']; W = run.S
def b(pid, v): return {"btType": "BTMParameterBoolean-144", "value": bool(v), "parameterId": pid}
run.upload_fs('../fs/airbrake_v1_v2.fs')
specs = osapi.fs_specs(did, wid, d['fs1']); print('specs', [s.get('featureType') for s in specs.get('featureSpecs', [])])
el = [e for e in osapi.get(f"/documents/d/{did}/w/{wid}/elements", params={"elementId": d['fs1']}) if e['id'] == d['fs1']][0]
opts = [b('v6', False), b('headfix', True), b('thinfin', False), b('noribs', True), b('hingem2', False), b('mg90s', True)]
for key, name, kw in (('ps_v9', 'V9-A - MG90S head, friend V5 fins on our hinge root, M3 everywhere, closed', {}),
                      ('ps_v9b', 'V9-B - open (90 deg fins, 65 deg rotor)', {'opening': 90, 'release': 65, 'button': 4.5})):
    if key in d: print(key, 'exists, skipped'); continue
    eid = osapi.new_element(did, wid, 'partstudio', name); d[key] = eid; run.save(d)
    osapi.add_feature(did, wid, eid, 'modularBrake', 'V9', d['fs1'], el['microversionId'], run.params(mode=5, compact=True, **kw) + opts)
    st, f = osapi.feature_states(did, wid, eid)
    print(name, {k: v.get('featureStatus') for k, v in st.items() if v.get('featureStatus') != 'OK'} or 'all OK')
    P = geom.fetch_parts(did, wid, eid); pickle.dump(P, open(W / f'{key}.pkl', 'wb')); print('  parts', len(P))
print('calls', osapi.calls_made())
