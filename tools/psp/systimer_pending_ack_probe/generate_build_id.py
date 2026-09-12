#!/usr/bin/env python3
import argparse, hashlib, json, pathlib
SCHEMA="psprecomp.systimer-pending-ack.manifest.v2"
PROBE_ID="psprecomp-systimer1-pending-ack-v2"
PAYLOAD_VERSION="2"
PAYLOAD_VERSION_NUMBER=2
RECORD_SIZE_BYTES=808
OUTPUT_PATH="host0:/psprecomp_systimer1_pending_ack_v2.bin"
def sha256_file(path): return hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()
def logical_source_name(path, profile=None):
    path=pathlib.Path(path)
    if profile is not None and path.resolve()==pathlib.Path(profile).resolve(): return "docs/hardware-results/"+path.name
    if path.parent.name=="metadata_handshake": return "tools/psp/metadata_handshake/"+path.name
    if path.parent.name=="llsc_local": return "tools/psp/llsc_local/"+path.name
    return "tools/psp/systimer_pending_ack_probe/"+path.name
def source_digest(paths, profile=None):
    entries=[]; seen=set()
    for raw in paths:
        p=pathlib.Path(raw); logical=logical_source_name(p, profile)
        if logical in seen: raise ValueError(f"duplicate logical source path {logical}")
        seen.add(logical); entries.append((logical,p))
    h=hashlib.sha256()
    for logical,p in sorted(entries):
        h.update(logical.encode()); h.update(b"\0"); h.update(p.read_bytes()); h.update(b"\0")
    return h.hexdigest()
def write_header(path,sources,profile):
    map_path=pathlib.Path(__file__).with_name("systimer_660.nidmap")
    text=("#pragma once\n"+f"#define PSPRECOMP_SYSTIMER_PENDING_ACK_PAYLOAD_VERSION_NUMBER {PAYLOAD_VERSION_NUMBER}u\n"+f"#define PSPRECOMP_SYSTIMER_PENDING_ACK_SOURCE_BUNDLE_SHA256 \"{source_digest(sources,profile)}\"\n"+f"#define PSPRECOMP_SYSTIMER_PENDING_ACK_IMPORT_MAP_SHA256 \"{sha256_file(map_path)}\"\n"+f"#define PSPRECOMP_SYSTIMER_PENDING_ACK_TRACE_PROFILE_SHA256 \"{sha256_file(profile)}\"\n")
    pathlib.Path(path).write_text(text,encoding="utf-8",newline="\n")
def write_manifest(path,prx,sources,profile,elf=None):
    map_path=pathlib.Path(__file__).with_name("systimer_660.nidmap")
    elf_path=elf if elf is not None else pathlib.Path(prx).with_suffix(".elf")
    result={"schema":SCHEMA,"probe_id":PROBE_ID,"payload_version":PAYLOAD_VERSION,"record_size_bytes":RECORD_SIZE_BYTES,"output_path":OUTPUT_PATH,"prx_sha256":sha256_file(prx),"elf_sha256":sha256_file(elf_path),"source_bundle_sha256":source_digest(sources,profile),"import_map_sha256":sha256_file(map_path),"trace_profile_sha256":sha256_file(profile)}
    pathlib.Path(path).write_text(json.dumps(result,indent=2,sort_keys=True)+"\n",encoding="utf-8",newline="\n")
def main():
    ap=argparse.ArgumentParser(); m=ap.add_mutually_exclusive_group(required=True)
    m.add_argument("--header",type=pathlib.Path); m.add_argument("--manifest",type=pathlib.Path)
    ap.add_argument("--prx",type=pathlib.Path); ap.add_argument("--elf",type=pathlib.Path); ap.add_argument("--profile",type=pathlib.Path,required=True); ap.add_argument("sources",nargs="+"); a=ap.parse_args()
    if a.header: write_header(a.header,a.sources,a.profile)
    else:
        if a.prx is None: ap.error("--manifest requires --prx")
        write_manifest(a.manifest,a.prx,a.sources,a.profile,a.elf)
if __name__=="__main__": main()
