#!/usr/bin/env python3
import argparse, hashlib, json, pathlib
def sha(path): return hashlib.sha256(path.read_bytes()).hexdigest()
def bundle(paths):
    digest = hashlib.sha256()
    for path in sorted((pathlib.Path(item) for item in paths), key=lambda item: item.name):
        digest.update(path.name.encode()); digest.update(b'\0'); digest.update(path.read_bytes()); digest.update(b'\0')
    return digest.hexdigest()
def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--header', type=pathlib.Path); parser.add_argument('--manifest', type=pathlib.Path)
    parser.add_argument('--prx', type=pathlib.Path); parser.add_argument('--profile', required=True, type=pathlib.Path)
    parser.add_argument('sources', nargs='+', type=pathlib.Path); args = parser.parse_args()
    digest = bundle(args.sources)
    if args.header:
        args.header.write_text('#pragma once\n#define PSPRECOMP_CP0_STATUS_IM2_TRANSITION_SOURCE_BUNDLE_SHA256 "' + digest + '"\n#define PSPRECOMP_CP0_STATUS_IM2_TRANSITION_PROFILE_SHA256 "' + sha(args.profile) + '"\n', newline='\n')
    elif args.manifest and args.prx:
        args.manifest.write_text(json.dumps({'schema':'psprecomp.cp0-status-im2-transition-probe.manifest.v1','probe_id':'psprecomp-cp0-status-im2-transition-v1','record_size_bytes':264,'prx_sha256':sha(args.prx),'source_bundle_sha256':digest,'profile_sha256':sha(args.profile)}, indent=2, sort_keys=True) + '\n', newline='\n')
    else: raise SystemExit('choose --header or --manifest with --prx')
if __name__ == '__main__': main()
