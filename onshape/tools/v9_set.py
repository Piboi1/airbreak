"""Set boolean options on V9-A (or another studio) in place and report the feature state. Usage: python3 v9_set.py ps_v9 mg90s=0 headfix=1 ... (2 requests)"""
import sys, copy
sys.path.insert(0, '.')
import run, osapi
d = run.ids(); did, wid = d['did'], d['wid']; eid = d[sys.argv[1]]
f = osapi.get(f"/partstudios/d/{did}/w/{wid}/e/{eid}/features")
ft = copy.deepcopy([x for x in f['features'] if x.get('featureType') == 'modularBrake'][0])
old = {q['parameterId']: q for q in ft['parameters']}
for kv in sys.argv[2:]:
    k, v = kv.split('='); old[k] = old.get(k, {"btType": "BTMParameterBoolean-144", "parameterId": k}); old[k]['value'] = v == '1'
ft['parameters'] = list(old.values())
r = osapi.post(f"/partstudios/d/{did}/w/{wid}/e/{eid}/features/updates", {"btType": "BTUpdateFeaturesCall-1748", "features": [ft],
               "serializationVersion": "1.2.23", "sourceMicroversion": f['sourceMicroversion'], "rejectMicroversionSkew": False})
print(sys.argv[2:], {k: v.get('featureStatus') for k, v in r['featureStates'].items()})
