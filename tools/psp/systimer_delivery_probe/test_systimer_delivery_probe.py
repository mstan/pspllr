#!/usr/bin/env python3
import importlib.util
import json
import os
import pathlib
import shlex
import shutil
import subprocess
import struct

HERE=pathlib.Path(__file__).resolve().parent
def load(name, filename):
    path = filename if isinstance(filename, pathlib.Path) else HERE/filename
    spec=importlib.util.spec_from_file_location(name,path); module=importlib.util.module_from_spec(spec); spec.loader.exec_module(module); return module
BUILD=load("build","generate_build_id.py"); NORMALIZE=load("normal","normalize_systimer_delivery_probe.py")
INSPECT=load("inspect","inspect_systimer_delivery_probe.py")
RESULT_UNATTEMPTED=0x80000000
def digest(ch): return (ch*64).encode("ascii")
def manifest(): return {"schema":BUILD.SCHEMA,"probe_id":BUILD.PROBE_ID,"payload_version":BUILD.PAYLOAD_VERSION,"record_size_bytes":BUILD.RECORD_SIZE_BYTES,"source_bundle_sha256":"a"*64,"import_map_sha256":"b"*64,"trace_profile_sha256":"c"*64}
def words(**overrides):
    values={
        "module_uid":0x04000001,"record_address":0x08900000,
        "allocation_result":0x00352341,"timer_id":0x00352341,
        "timer_index":1,"compare_value":65535,"wait_iterations":2000000,
        "set_handler_result":0,"start_result":0,"callback_count":1,
        "callback_first_timer_id":0x00352341,"callback_first_timer_count":65535,
        "callback_first_common":0x08900000,"callback_first_unknown":0,
        "callback_first_status":0x00088601,"callback_first_cause":0x90008000,
        "callback_first_latch":1,"callback_last_timer_id":0x00352341,
        "callback_last_timer_count":65535,"callback_last_common":0x08900000,
        "callback_last_unknown":0,"callback_last_status":0x00088601,
        "callback_last_cause":0x90008000,"callback_last_latch":1,
        "cleanup_clear":0,"cleanup_stop":0,"cleanup_free":0,
        "cleanup_attempted":7,"cleanup_succeeded":7,"phase":7,
        "first_failure_stage":0,"first_failure_result":0,"wait_outcome":1,
        "output_open_attempted":1,"output_open_result":3,
    }
    values.update(overrides)
    order=[
        "module_uid","record_address","allocation_result","timer_id","timer_index","compare_value",
        "wait_iterations","set_handler_result","start_result","callback_count",
        "callback_first_timer_id","callback_first_timer_count","callback_first_common",
        "callback_first_unknown","callback_first_status","callback_first_cause",
        "callback_first_latch","callback_last_timer_id","callback_last_timer_count",
        "callback_last_common","callback_last_unknown","callback_last_status",
        "callback_last_cause","callback_last_latch","cleanup_clear","cleanup_stop",
        "cleanup_free","cleanup_attempted","cleanup_succeeded","phase",
        "first_failure_stage","first_failure_result","wait_outcome",
        "output_open_attempted","output_open_result"]
    return [values[name] & 0xffffffff for name in order]+[0]*8+[0,BUILD.RECORD_SIZE_BYTES,0x31525453]
def record(**overrides):
    raw=bytearray(NORMALIZE.RECORD.pack(b"PSPSTD01",1,BUILD.PAYLOAD_VERSION_NUMBER,digest("a"),digest("b"),digest("c"),*words(**overrides)))
    struct.pack_into("<I",raw,NORMALIZE.FNV_OFFSET,NORMALIZE.checksum(raw)); return bytes(raw)
def parsed(**overrides): return NORMALIZE.parse_record(record(**overrides),manifest())
def assert_not_delivery(reason, **overrides):
    value=parsed(**overrides)
    assert value["delivery_observed"] is False, reason
    assert value["raw_hex"] == record(**overrides).hex()
def main():
    raw=record(); ok=NORMALIZE.parse_record(raw,manifest())
    assert ok["delivery_observed"] and ok["cleanup_complete"] and ok["raw_hex"]==raw.hex()
    assert ok["callback"]["first"]["cause"]=="0x90008000"
    assert ok["callback"]["last"]["timer_id"]["value"] == 0x00352341
    assert_not_delivery("allocation failure", allocation_result=0x800200cd, timer_id=RESULT_UNATTEMPTED, timer_index=0xffffffff, set_handler_result=RESULT_UNATTEMPTED, start_result=RESULT_UNATTEMPTED, callback_count=0, callback_first_timer_id=RESULT_UNATTEMPTED, callback_last_timer_id=RESULT_UNATTEMPTED, cleanup_clear=RESULT_UNATTEMPTED, cleanup_stop=RESULT_UNATTEMPTED, cleanup_free=RESULT_UNATTEMPTED, cleanup_attempted=0, cleanup_succeeded=0, first_failure_stage=2, first_failure_result=0x800200cd, wait_outcome=0)
    assert_not_delivery("wrong timer callback", callback_first_timer_id=0x00352340)
    assert_not_delivery("timer low bits mismatch", timer_id=0x00352340)
    assert_not_delivery("unexpected timer index", allocation_result=0x00352340, timer_id=0x00352340, timer_index=0, callback_first_timer_id=0x00352340, callback_last_timer_id=0x00352340)
    assert_not_delivery("wrong compare", compare_value=65534)
    assert_not_delivery("wrong wait", wait_iterations=1999999)
    assert_not_delivery("wrong phase", phase=6)
    assert_not_delivery("host0 open not attempted", output_open_attempted=0)
    assert_not_delivery("host0 open failed", output_open_result=0xfffffffe)
    assert_not_delivery("first failure result not clean", first_failure_result=0xffffffff)
    assert_not_delivery("repeated callback", callback_count=2)
    assert_not_delivery("first common mismatch", callback_first_common=0x08900004)
    assert_not_delivery("last common mismatch", callback_last_common=0x08900004)
    assert_not_delivery("cleanup failure", cleanup_succeeded=3, cleanup_free=0x800200d3, first_failure_stage=8, first_failure_result=0x800200d3)
    assert_not_delivery("false cleanup mask", cleanup_attempted=3, cleanup_succeeded=7)
    bad=bytearray(raw); bad[244]^=1
    decoded=NORMALIZE.parse_record(bytes(bad),manifest())
    assert "structural checksum mismatch" in decoded["structural_errors"]
    assert decoded["delivery_observed"] is False and decoded["raw_hex"] == bytes(bad).hex()
    bad=bytearray(raw); struct.pack_into("<I",bad,384,331); struct.pack_into("<I",bad,NORMALIZE.FNV_OFFSET,NORMALIZE.checksum(bad))
    decoded=NORMALIZE.parse_record(bytes(bad),manifest())
    assert "record_size tail mismatch" in decoded["structural_errors"]
    assert decoded["delivery_observed"] is False
    source=(HERE/"main.c").read_text(encoding="utf-8")
    assert "RESULT_UNATTEMPTED" in source and "note_first_failure" in source
    assert "return output_result != 0 ? output_result" in source
    run_lifecycle_c_tests()
    readme=(HERE/"README.md").read_text(encoding="utf-8")
    readme_flat=" ".join(readme.split())
    assert "wsl.exe --cd" in readme_flat and "Callback Cause may already reflect" in readme_flat
    artifacts={"elf":HERE/"psprecomp_systimer_delivery.elf","prx":HERE/"psprecomp_systimer_delivery.prx","manifest":HERE/"psprecomp_systimer_delivery.manifest.json"}
    profile=HERE.parents[2]/"docs/hardware-results/PSP-1000-660ME-20260728.profile.json"
    if all(path.exists() for path in artifacts.values()) and profile.exists():
        built_manifest=json.loads(artifacts["manifest"].read_text(encoding="utf-8"))
        sources=[HERE/name for name in ["main.c","callback_context.S","exports.exp","systimer_660.nidmap","Makefile","generate_build_id.py","inspect_systimer_delivery_probe.py","normalize_systimer_delivery_probe.py","test_systimer_delivery_probe.py","test_systimer_delivery_lifecycle.c","README.md"]]+[HERE.parent/"metadata_handshake/inspect_metadata_handshake.py",profile]
        if (built_manifest.get("payload_version") != BUILD.PAYLOAD_VERSION or
                built_manifest.get("source_bundle_sha256") != BUILD.source_digest(sources, profile)):
            print("skipping stale built-artifact inspection")
            print("systimer-delivery host fixtures passed")
            return
        result=INSPECT.inspect(artifacts["elf"],artifacts["prx"],artifacts["manifest"],profile,sources)
        assert result["callback_context"]["exact_words"][0] == "0x40086000"
        assert result["safety"]["direct_timer_or_intc_mmio"] is False
    print("systimer-delivery host fixtures passed")

def run_lifecycle_c_tests():
    compiler=os.environ.get("CC") or shutil.which("cc") or shutil.which("gcc")
    if compiler is None:
        raise AssertionError("no host C compiler available for lifecycle tests")
    compiler_text=str(compiler)
    msys_host=os.name != "nt" and (compiler_text.startswith("/c/") or "msys64" in compiler_text.lower())
    out_dir=HERE/"__pycache__"
    out_dir.mkdir(exist_ok=True)
    exe=out_dir/("systimer_delivery_lifecycle_test.exe" if os.name=="nt" or msys_host else "systimer_delivery_lifecycle_test")
    env=os.environ.copy()
    if msys_host:
        bash="/c/msys64/usr/bin/bash.exe"
        clean_path="/mingw64/bin:/usr/local/bin:/usr/bin:/bin"
        compile_line="PATH={} cc -std=c11 -Wall -Wextra -Werror -O0 -I {} {} -o {}".format(
            shlex.quote(clean_path), shlex.quote(str(HERE)),
            shlex.quote(str(HERE/"test_systimer_delivery_lifecycle.c")),
            shlex.quote(str(exe)))
        run_checked([bash,"-lc",compile_line], env)
        run_checked([bash,"-lc","PATH={} {}".format(shlex.quote(clean_path), shlex.quote(str(exe)))], env)
        return
    command=[compiler,"-std=c11","-Wall","-Wextra","-Werror","-O0","-I",str(HERE),str(HERE/"test_systimer_delivery_lifecycle.c"),"-o",str(exe)]
    if os.name != "nt":
        env["PATH"]="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"
    run_checked(command, env)
    run_checked([str(exe)], env)

def run_checked(command, env):
    result=subprocess.run(command,cwd=HERE,env=env,text=True,capture_output=True)
    if result.returncode != 0:
        if result.stdout:
            print(result.stdout, end="")
        if result.stderr:
            print(result.stderr, end="")
        raise subprocess.CalledProcessError(result.returncode, command)
if __name__=="__main__": main()
