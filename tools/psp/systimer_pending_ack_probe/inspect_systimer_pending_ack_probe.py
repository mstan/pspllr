#!/usr/bin/env python3
import argparse, hashlib, importlib.util, json, pathlib, struct, sys
HERE=pathlib.Path(__file__).resolve().parent
def load(n,p):
    spec=importlib.util.spec_from_file_location(n,p); m=importlib.util.module_from_spec(spec); sys.modules[n]=m; spec.loader.exec_module(m); return m
BASE=load("metadata", HERE.parent/"metadata_handshake"/"inspect_metadata_handshake.py")
UTIL=load("elf_symbols", HERE.parent/"llsc_local"/"inspect_llsc_probe.py")
BUILD=load("build", HERE/"generate_build_id.py")
OUTPUT_PATH=b"host0:/psprecomp_systimer1_pending_ack_v2.bin\0"; EXPECTED_MODULE=b"pspstpendack"
HELPERS={
"psprecomp_capture_intc_snapshot":(0x40084800,0xAC880000,0x40086000,0xAC880004,0x40086800,0xAC880008,0x70080024,0xAC88000C,0x3C09BC30,0x8D2A0004,0xAC8A0010,0x8D2A0008,0xAC8A0014,0x40084800,0xAC880018,0x03E00008,0),
"psprecomp_read_timer1_base_once":(0x40084800,0xAC880000,0x3C09BC50,0x8D2A0014,0xAC8A0004,0x40084800,0xAC880008,0x03E00008,0),
"psprecomp_read_timer1_data_once":(0x40084800,0xAC880000,0x3C09BC50,0x8D2A0010,0xAC8A0004,0x40084800,0xAC880008,0x03E00008,0),
"psprecomp_poll_systimer1_pending":(0x40084800,0xAC880000,0xAC800008,0xAC80000C,0xAC800010,0xAC800014,0x3C09BC30,0x3C0F0001,0x00005821,0x8D2A0004,0xAC8A0010,0x014FC024,0x13000006,0x00000000,0x24190001,0xAC99000C,0xAC990014,0x10000010,0x00000000,0x400C4800,0x01886823,0x01A6702B,0x15C00005,0x00000000,0x24190002,0xAC990014,0x10000007,0x00000000,0x256B0001,0x0165702B,0x15C0FFEA,0x00000000,0x24190003,0xAC990014,0x400C4800,0xAC8C0004,0xAC8B0008,0x03E00008,0x00000000),
}
class InspectionError(ValueError): pass
def sha256(p): return hashlib.sha256(pathlib.Path(p).read_bytes()).hexdigest()
def validate_manifest(path,elf,prx,profile,sources):
    m=json.loads(path.read_text()); exp={"schema":BUILD.SCHEMA,"probe_id":BUILD.PROBE_ID,"payload_version":BUILD.PAYLOAD_VERSION,"record_size_bytes":BUILD.RECORD_SIZE_BYTES,"output_path":BUILD.OUTPUT_PATH,"prx_sha256":sha256(prx),"elf_sha256":sha256(elf),"source_bundle_sha256":BUILD.source_digest(sources,profile),"import_map_sha256":sha256(HERE/"systimer_660.nidmap"),"trace_profile_sha256":sha256(profile)}
    for k,v in exp.items():
        if m.get(k)!=v: raise InspectionError(f"manifest {k} mismatch")
    return m
def words_for(elf_path,image,sym):
    funcs=UTIL.function_symbols(elf_path)
    if sym not in funcs: raise InspectionError(f"missing {sym}")
    a,s=funcs[sym]; return a,tuple(struct.unpack(f"<{s//4}I", image.read_virtual(a,s)))
def validate_image(elf_path,image):
    info=image.sections.get(".rodata.sceModuleInfo")
    if info is None or info.data[4:32].split(b"\0",1)[0]!=EXPECTED_MODULE: raise InspectionError("module identity mismatch")
    blob=b"".join(sec.data for sec in image.sections.values())
    if blob.count(OUTPUT_PATH)!=1: raise InspectionError("exclusive output path mismatch")
    if b"psprecomp_systimer1_delivery_v1.bin" in blob: raise InspectionError("delivery output path present")
    helpers={}
    for sym,expected in HELPERS.items():
        a,w=words_for(elf_path,image,sym)
        if w!=expected: raise InspectionError(f"{sym} instruction mismatch")
        helpers[sym]={"address":f"0x{a:08X}","word_count":len(w),"sha256":hashlib.sha256(b"".join(x.to_bytes(4,'little') for x in w)).hexdigest()}
    text=image.sections.get(".text"); words=struct.unpack(f"<{len(text.data)//4}I", text.data)
    reg_hi={}
    for word in words:
        op=word>>26; rs=(word>>21)&31; rt=(word>>16)&31
        if op==0x2f or op in (0x30,0x38): raise InspectionError("CACHE/LLSC forbidden")
        if op==0x10 and rs!=0: raise InspectionError("COP0 write forbidden")
        if op==0x1c and (word & 0x3f)==0x26: raise InspectionError("MTIC interrupt latch write forbidden")
        if op==0x0f:
            reg_hi[rt]=word & 0xffff
            continue
        if op in (0x28,0x29,0x2b) and reg_hi.get(rs) in (0xBC30,0xBC50):
            raise InspectionError("raw timer/INTC store forbidden")
        if rt: reg_hi.pop(rt, None)
    return helpers
def inspect(elf_path,prx_path,manifest_path,profile_path,sources):
    manifest=validate_manifest(manifest_path,elf_path,prx_path,profile_path,sources)
    elf,prx=BASE.parse_elf(elf_path),BASE.parse_elf(prx_path)
    helpers=validate_image(elf_path,elf); validate_image(elf_path,prx)
    return {"schema":"psprecomp.systimer-pending-ack.static-inspection.v2","review_status":"static_inspection_passed_not_executed","probe_id":BUILD.PROBE_ID,"manifest":manifest,"helpers":helpers,"safety":{"raw_timer_or_intc_stores":False,"mtc0_or_mtic":False,"elf_sha256_verified":True,"cache":False,"ll_sc":False,"suspended_region":"StartCount then assembly poll/read snapshots only","exclusive_output":BUILD.OUTPUT_PATH}}
def main():
    ap=argparse.ArgumentParser(); ap.add_argument("--elf",type=pathlib.Path,required=True); ap.add_argument("--prx",type=pathlib.Path,required=True); ap.add_argument("--manifest",type=pathlib.Path,required=True); ap.add_argument("--profile",type=pathlib.Path,required=True); ap.add_argument("--output",type=pathlib.Path,required=True); ap.add_argument("sources",nargs="+",type=pathlib.Path); a=ap.parse_args()
    try: a.output.write_text(json.dumps(inspect(a.elf,a.prx,a.manifest,a.profile,a.sources),indent=2,sort_keys=True)+"\n")
    except Exception as e: print(f"SYSTIMER pending-ack inspection failed: {e}",file=sys.stderr); return 2
    return 0
if __name__=="__main__": raise SystemExit(main())
