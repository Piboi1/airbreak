"""Build V8 (linkage airbrake) in Onshape: new feature studio + V8-A (closed) and V8-B (open 60 deg) part studios. About 14 requests.
Usage: python3 v8_onshape.py upload | build"""
import sys, json, pickle
sys.path.insert(0, '.')
import run, osapi, geom
d = run.ids(); did, wid = d['did'], d['wid']; W = run.S
step = sys.argv[1]
if step == 'upload':
    if 'fs_v8' not in d:
        d['fs_v8'] = osapi.new_element(did, wid, 'featurestudio', 'V8 linkage airbrake (source)'); run.save(d)
    osapi.set_feature_studio(did, wid, d['fs_v8'], open('../fs/airbrake_v8_linkage.fs').read())
    specs = osapi.fs_specs(did, wid, d['fs_v8'])
    print('feature specs:', [s.get('featureType') for s in specs.get('featureSpecs', [])])
elif step == 'build':
    def b(pid, v): return {"btType": "BTMParameterBoolean-144", "value": bool(v), "parameterId": pid}
    for key, name, op in (('ps_v8', 'V8-A - linkage airbrake, closed', 0), ('ps_v8b', 'V8-B - linkage airbrake, open 60 deg', 60)):
        eid = d.get(key) or osapi.new_element(did, wid, 'partstudio', name); d[key] = eid; run.save(d)
        if 'mv' not in dir():
            el = [e for e in osapi.get(f"/documents/d/{did}/w/{wid}/elements", params={"elementId": d['fs_v8']}) if e['id'] == d['fs_v8']][0]
            mv = el['microversionId']                    # the feature studio's own microversion (a document microversion is refused)
        osapi.add_feature(did, wid, eid, 'linkageBrakeV8', 'V8 linkage airbrake', d['fs_v8'], mv, [osapi.qty('opening', op), b('refs', True)])
        st, f = osapi.feature_states(did, wid, eid)
        print(name, {k: v.get('featureStatus') for k, v in st.items() if v.get('featureStatus') != 'OK'} or 'all OK')
        parts = geom.fetch_parts(did, wid, eid); pickle.dump(parts, open(W / f'{key}.pkl', 'wb'))
        for _, (n, m) in sorted(parts.items(), key=lambda x: x[1][0]): print('   %-70s %8.0f mm3' % (n[:70], m.volume))
print('calls this run', osapi.calls_made())
