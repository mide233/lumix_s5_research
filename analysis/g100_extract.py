#!/usr/bin/env python3
"""Extract all G100 V1.3 sections using the single-source upd_table model."""
import hashlib, json, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'notes', 'repos',
                                'S5-reverse-engineering', '11_密码学_正确偏移密钥搜索_20261016'))
import upd_table as U

fw = sys.argv[1] if len(sys.argv) > 1 else 'official_firmware/G100_V13.bin'
outdir = sys.argv[2] if len(sys.argv) > 2 else 'analysis/g100_sections'
os.makedirs(outdir, exist_ok=True)
raw = U.load(fw)
es = U.entries(raw)
meta = []
for e in es:
    d = U.data(raw, e)
    p = os.path.join(outdir, e['name'] + '.bin')
    with open(p, 'wb') as f:
        f.write(d)
    calc = hashlib.sha256(d).hexdigest()
    meta.append({**{k: e[k] for k in ('idx','name','doff','size','addr','type','abs_off')},
                 'sha_record': e['sha_hex'], 'sha_calc': calc, 'sha_ok': calc == e['sha_hex'],
                 'iv': e['iv_hex']})
    print(f"{e['idx']:3d} {e['name']:<12} off=0x{e['abs_off']:08x} size=0x{e['size']:08x} "
          f"type={e['type']} sha={'OK' if calc == e['sha_hex'] else 'MISMATCH'}")
with open(os.path.join(outdir, 'sections.json'), 'w') as f:
    json.dump(meta, f, indent=1)
print('wrote', outdir, 'sections', len(meta))
