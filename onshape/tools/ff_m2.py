"""Switch the 'V6-B housing + friend V5 fins' tab to the M2 hinge pin, in place (features/updates). About 7 requests."""
import sys, copy, pickle
sys.path.insert(0, '.')
import run, osapi, geom
d = run.ids(); did, wid, eid = d['did'], d['wid'], d['ps_ff']; W = run.S
run.upload_fs('../fs/airbrake_v1_v2.fs')
el = [e for e in osapi.get(f"/documents/d/{did}/w/{wid}/elements", params={"elementId": d['fs1']}) if e['id'] == d['fs1']][0]
f = osapi.get(f"/partstudios/d/{did}/w/{wid}/e/{eid}/features")
ft = copy.deepcopy([x for x in f['features'] if x.get('featureType') == 'modularBrake'][0])
ft['namespace'] = f"e{d['fs1']}::m{el['microversionId']}"
old = {q['parameterId']: q for q in ft['parameters']}
for pid, v in (('noribs', True), ('hingem2', True)):
    if pid in old: old[pid]['value'] = v
    else: old[pid] = {"btType": "BTMParameterBoolean-144", "value": v, "parameterId": pid}
ft['parameters'] = list(old.values())
r = osapi.post(f"/partstudios/d/{did}/w/{wid}/e/{eid}/features/updates", {"btType": "BTUpdateFeaturesCall-1748", "features": [ft],
               "serializationVersion": "1.2.23", "sourceMicroversion": f['sourceMicroversion'], "rejectMicroversionSkew": False})
print({k: v.get('featureStatus') for k, v in r['featureStates'].items()})
P = geom.fetch_parts(did, wid, eid); pickle.dump(P, open(W / 'ps_ff.pkl', 'wb'))
for _, (n, m) in P.items(): print('  %-60s %6.0f' % (n[:60], m.volume))
print('calls', osapi.calls_made())
