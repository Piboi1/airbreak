"""Re-upload the V8 source and update V8-A (closed) / V8-B (open, full) in place (features/updates), then download meshes. About 10 requests."""
import sys, copy, pickle
sys.path.insert(0, '.')
import run, osapi, geom
d = run.ids(); did, wid = d['did'], d['wid']; W = run.S
osapi.set_feature_studio(did, wid, d['fs_v8'], open('../fs/airbrake_v8_linkage.fs').read())
specs = osapi.fs_specs(did, wid, d['fs_v8']); print('specs', [s.get('featureType') for s in specs.get('featureSpecs', [])])
el = [e for e in osapi.get(f"/documents/d/{did}/w/{wid}/elements", params={"elementId": d['fs_v8']}) if e['id'] == d['fs_v8']][0]
for key, op in (('ps_v8', 0), ('ps_v8b', 40)):
    eid = d[key]
    f = osapi.get(f"/partstudios/d/{did}/w/{wid}/e/{eid}/features")
    ft = copy.deepcopy([x for x in f['features'] if x.get('featureType') == 'linkageBrakeV8'][0])
    ft['namespace'] = f"e{d['fs_v8']}::m{el['microversionId']}"
    for q in ft['parameters']:
        if q['parameterId'] == 'opening': q['value'] = float(op); q['expression'] = str(op)
    r = osapi.post(f"/partstudios/d/{did}/w/{wid}/e/{eid}/features/updates", {"btType": "BTUpdateFeaturesCall-1748", "features": [ft],
                   "serializationVersion": "1.2.23", "sourceMicroversion": f['sourceMicroversion'], "rejectMicroversionSkew": False})
    print(key, {k: v.get('featureStatus') for k, v in r['featureStates'].items()})
    parts = geom.fetch_parts(did, wid, eid); pickle.dump(parts, open(W / f'{key}.pkl', 'wb'))
print('calls', osapi.calls_made())
