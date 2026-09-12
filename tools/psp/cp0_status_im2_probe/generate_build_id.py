#!/usr/bin/env python3
import argparse, hashlib, json, pathlib
HERE = pathlib.Path(__file__).resolve().parent
def sha(path): return hashlib.sha256(path.read_bytes()).hexdigest()
def bundle(paths):
    h = hashlib.sha256()
    for path in sorted((pathlib.Path(p) for p in paths), key=lambda p: p.name):
        h.update(path.name.encode()); h.update(b"\0"); h.update(path.read_bytes()); h.update(b"\0")
    return h.hexdigest()
def main():
    p=argparse.ArgumentParser(); p.add_argument('--header',type=pathlib.Path); p.add_argument('--manifest',type=pathlib.Path); p.add_argument('--prx',type=pathlib.Path); p.add_argument('--profile',type=pathlib.Path,required=True); p.add_argument('sources',nargs='+',type=pathlib.Path); a=p.parse_args()
    digest=bundle(a.sources)
    if a.header:
        a.header.write_text('#pragma once\n#define PSPRECOMP_CP0_STATUS_IM2_SOURCE_BUNDLE_SHA256 "'+digest+'"\n#define PSPRECOMP_CP0_STATUS_IM2_PROFILE_SHA256 "'+sha(a.profile)+'"\n',newline='\n')
    elif a.manifest and a.prx:
        a.manifest.write_text(json.dumps({'schema':'psprecomp.cp0-status-im2-probe.manifest.v1','probe_id':'psprecomp-cp0-status-im2-v1','record_size_bytes':236,'prx_sha256':sha(a.prx),'source_bundle_sha256':digest,'profile_sha256':sha(a.profile)},indent=2,sort_keys=True)+'\n',newline='\n')
    else: raise SystemExit('choose --header or --manifest with --prx')
if __name__ == '__main__': main()
