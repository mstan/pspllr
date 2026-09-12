#!/usr/bin/env python3
import contextlib, hashlib, importlib.util, io, json, os, pathlib, struct, sys, tempfile
HERE = pathlib.Path(__file__.replace("\\", "/")).resolve().parent

def load(name, filename):
    spec = importlib.util.spec_from_file_location(name, HERE / filename); module = importlib.util.module_from_spec(spec); spec.loader.exec_module(module); return module
BUILD = load("test_build", "generate_build_id.py")
NORMALIZE = load("test_normalize", "normalize_systemtime_read_probe.py")
INSPECT = load("test_inspect", "inspect_systemtime_read_probe.py")

def digest(ch): return (ch * 64).encode("ascii")
def v2_manifest():
    return {"schema": BUILD.SCHEMA, "probe_id": BUILD.PROBE_ID, "payload_version": BUILD.PAYLOAD_VERSION,
            "read_address": BUILD.READ_ADDRESS, "record_size_bytes": BUILD.RECORD_SIZE_BYTES,
            "interval_kind_count": BUILD.INTERVAL_KIND_COUNT, "interval_repeat_count": BUILD.INTERVAL_REPEAT_COUNT,
            "interval_row_count": BUILD.INTERVAL_ROW_COUNT, "busy_iterations": list(BUILD.BUSY_ITERATIONS),
            "delay_microseconds": list(BUILD.DELAY_MICROSECONDS), "output_path": BUILD.OUTPUT_PATH,
            "source_bundle_sha256": "a"*64, "sequence_words_sha256": "b"*64, "trace_profile_sha256": "c"*64}
def v1_manifest():
    return {"schema": BUILD.V1_SCHEMA, "probe_id": BUILD.V1_PROBE_ID, "payload_version": BUILD.V1_PAYLOAD_VERSION,
            "read_address": BUILD.READ_ADDRESS, "record_size_bytes": BUILD.V1_RECORD_SIZE_BYTES,
            "source_bundle_sha256": "a"*64, "sequence_words_sha256": "b"*64, "trace_profile_sha256": "c"*64}
def pack_sample(count, time): return [count, time, count + 7, 0x00088601, 0x90000020, 1]
def checksum_into(raw, offset): struct.pack_into("<I", raw, offset, NORMALIZE.checksum(raw, len(raw), offset))

def make_v1_record():
    words = [BUILD.READ_ADDRESS,1,0,0x00088601,0x90000020,1,100,10,110,200,11,211,300,30,330,400,40,0x00088601,0x90000020,1,BUILD.V1_NOP_DELAY_SHORT,BUILD.V1_NOP_DELAY_LONG,0,0,0,0,0,0,BUILD.V1_RECORD_SIZE_BYTES,0x31525453]
    raw = bytearray(NORMALIZE.V1_RECORD.pack(b"PSPSTR01",1,1,digest("a"),digest("b"),digest("c"),0x04000001,*words))
    checksum_into(raw, NORMALIZE.V1_FNV_OFFSET)
    return bytes(raw)

def make_v2_record(delta_offset=0, completed_rows=BUILD.INTERVAL_ROW_COUNT, fatal_stage=0, bad_operation=False, freq_change=False,
                   start_system=100000, repeat_mutation=False, kind_mutation=False,
                   delay_api_offset=0, host_open=3):
    prefix_words = [BUILD.READ_ADDRESS,222,111,223 if freq_change else 222,111,BUILD.INTERVAL_KIND_COUNT,BUILD.INTERVAL_REPEAT_COUNT,BUILD.INTERVAL_ROW_COUNT,completed_rows,fatal_stage,0x1000,0x2000,BUILD.BUSY_ITERATIONS[0],BUILD.BUSY_ITERATIONS[1],BUILD.DELAY_MICROSECONDS[0],BUILD.DELAY_MICROSECONDS[1],host_open,0x80000001,0x80000001,0x00088601,0x90000020,1,0x00088601,0x90000020,1,0,0,0,0,0,0,0,0]
    raw = bytearray(NORMALIZE.V2_PREFIX.pack(b"PSPSTR02",2,2,digest("a"),digest("b"),digest("c"),0x04000002,*prefix_words))
    rows = bytearray()
    system = start_system & 0xffffffffffffffff
    count = 1000
    ordinal = 0
    for repeat in range(BUILD.INTERVAL_REPEAT_COUNT):
        for kind in range(BUILD.INTERVAL_KIND_COUNT):
            if ordinal >= completed_rows:
                rows.extend(NORMALIZE.V2_ROW.pack(*([0] * 28)))
                ordinal += 1
                continue
            param = 1000 if kind in (0,2) else 10000
            if kind == 0: direct_delta = 24
            elif kind == 1: direct_delta = 227
            elif kind == 2: direct_delta = 1030 + delta_offset
            else: direct_delta = 10030 + delta_offset
            api_delta = (1030 if kind == 2 else 10030) if kind in (2,3) else direct_delta + 2
            if kind in (2,3): api_delta += delay_api_offset
            before = pack_sample(count, system & 0xffffffff)
            after = pack_sample(count + 100, (system + direct_delta) & 0xffffffff)
            op = 0x80020001 if bad_operation and ordinal == 2 else 0
            row_repeat = 0 if repeat_mutation and ordinal == 4 else repeat
            row_kind = 1 if kind_mutation and ordinal == 4 else kind
            values = [row_kind, row_repeat, ordinal, param, 222,111, system & 0xffffffff, (system >> 32) & 0xffffffff]
            values += before
            values += [op]
            values += after
            api_after = (system + api_delta) & 0xffffffffffffffff
            values += [api_after & 0xffffffff, (api_after >> 32) & 0xffffffff, 222,111,0,0,0]
            rows.extend(NORMALIZE.V2_ROW.pack(*values))
            system = (system + api_delta + 50) & 0xffffffffffffffff
            count += 500
            ordinal += 1
    raw.extend(rows)
    raw.extend(struct.pack("<3I", BUILD.RECORD_SIZE_BYTES, 0x32525453, 0))
    checksum_into(raw, BUILD.STRUCTURAL_CHECKSUM_OFFSET)
    return bytes(raw)

def rejects(data, text, manifest=None):
    try: NORMALIZE.parse_record(data, v2_manifest() if manifest is None else manifest)
    except NORMALIZE.NormalizeError as error:
        assert text in str(error), (text,error); return
    raise AssertionError("mutation unexpectedly accepted")

def test_v1_preserved():
    raw = make_v1_record()
    parsed=NORMALIZE.parse_record(raw, v1_manifest())
    assert parsed["payload_version"] == 1
    assert parsed["raw_hex"] == raw.hex()
    assert parsed["systemtime_deltas"] == [1,19,10]
    assert parsed["rate_evidence"]["usable"] is False

def test_v2_normalizer_rate_guard():
    parsed=NORMALIZE.parse_record(make_v2_record(), v2_manifest())
    assert parsed["payload_version"] == 2
    assert parsed["rate_evidence"]["usable"] is True
    assert parsed["raw_hex"] == make_v2_record().hex()
    assert parsed["rate_evidence"]["tolerance_policy"]["relative_percent"] == 5
    assert parsed["rate_evidence"]["tolerance_policy"]["floor_us"] == 100
    assert parsed["rate_evidence"]["tolerance_policy"]["maximum_allowed_difference_us"] == 501
    assert "1 MHz precision" in parsed["rate_evidence"]["tolerance_policy"]["resolution_limit"]
    assert parsed["output_persistence"]["qualified"] is False
    assert parsed["host0_results_recorded_before_write"]["write"] == -2147483647
    assert parsed["host0_results_recorded_before_write"]["close"] == -2147483647
    mismatch=NORMALIZE.parse_record(make_v2_record(delta_offset=500), v2_manifest())
    assert mismatch["rate_evidence"]["usable"] is False
    assert any("delay direct/API delta mismatch" in reason for reason in mismatch["rate_evidence"]["reasons"])
    partial=NORMALIZE.parse_record(make_v2_record(completed_rows=2), v2_manifest())
    assert partial["rate_evidence"]["usable"] is False
    assert partial["raw_hex"] == make_v2_record(completed_rows=2).hex()
    assert partial["completed_rows"] == 2
    assert len(partial["rows"]) == BUILD.INTERVAL_ROW_COUNT
    assert partial["rows"][2]["execution_ordinal"] == 0
    failed=NORMALIZE.parse_record(make_v2_record(bad_operation=True), v2_manifest())
    assert failed["rate_evidence"]["usable"] is False
    failed_raw=make_v2_record(bad_operation=True)
    assert failed["raw_sha256"] == hashlib.sha256(failed_raw).hexdigest()
    assert failed["rows"][2]["operation_status"] == -2147352575
    assert failed["rows"][2]["direct_before"]["systemtime"] == "0x00018803"
    changed=NORMALIZE.parse_record(make_v2_record(freq_change=True), v2_manifest())
    assert changed["rate_evidence"]["usable"] is False
    near_tolerance=NORMALIZE.parse_record(make_v2_record(delta_offset=100), v2_manifest())
    assert near_tolerance["rate_evidence"]["usable"] is True
    over_tolerance=NORMALIZE.parse_record(make_v2_record(delta_offset=101), v2_manifest())
    assert over_tolerance["rate_evidence"]["usable"] is False
    too_short=NORMALIZE.parse_record(make_v2_record(delay_api_offset=-1000), v2_manifest())
    assert too_short["rate_evidence"]["usable"] is False
    assert any("shorter than requested delay" in reason for reason in too_short["rate_evidence"]["reasons"])
    repeated=NORMALIZE.parse_record(make_v2_record(repeat_mutation=True), v2_manifest())
    assert repeated["rate_evidence"]["usable"] is False
    assert any("repeat index mismatch" in reason for reason in repeated["rate_evidence"]["reasons"])
    reordered=NORMALIZE.parse_record(make_v2_record(kind_mutation=True), v2_manifest())
    assert reordered["rate_evidence"]["usable"] is False
    assert any("interval order mismatch" in reason for reason in reordered["rate_evidence"]["reasons"])
    opened=NORMALIZE.parse_record(make_v2_record(host_open=0xffffffff), v2_manifest())
    assert opened["rate_evidence"]["usable"] is False
    assert any("host0 open failed" in reason for reason in opened["rate_evidence"]["reasons"])
    wrapped=NORMALIZE.parse_record(make_v2_record(start_system=(1 << 64) - 10), v2_manifest())
    assert wrapped["rate_evidence"]["usable"] is True
    assert wrapped["rows"][0]["api_system_after"] < wrapped["rows"][0]["api_system_before"]
    unbound=NORMALIZE.parse_record(make_v2_record(), None)
    assert unbound["rate_evidence"]["usable"] is False
    assert any("manifest required" in reason for reason in unbound["rate_evidence"]["reasons"])
    rejects(make_v2_record(), "manifest must be a JSON object", [])
    tampered=bytearray(make_v2_record()); tampered[216]^=1; rejects(bytes(tampered),"structural checksum")
    tampered=bytearray(make_v2_record()); struct.pack_into("<I",tampered,212,0); checksum_into(tampered,BUILD.STRUCTURAL_CHECKSUM_OFFSET); rejects(bytes(tampered),"SystemTime read address")

def invoke_normalizer(raw_path, output_path, manifest_path=None):
    argv = list(sys.argv)
    try:
        sys.argv = ["normalize_systemtime_read_probe.py", str(raw_path)]
        if manifest_path is not None: sys.argv += ["--manifest", str(manifest_path)]
        if output_path is not None: sys.argv += ["--output", str(output_path)]
        with contextlib.redirect_stdout(io.StringIO()) as stdout, contextlib.redirect_stderr(io.StringIO()):
            status = NORMALIZE.main()
        return status, stdout.getvalue()
    finally:
        sys.argv = argv

def test_failure_envelope_and_output_alias_guards():
    with tempfile.TemporaryDirectory() as directory:
        root = pathlib.Path(directory)
        raw_path = root / "capture.bin"
        output_path = root / "normalized.json"
        corrupt = bytearray(make_v2_record()); corrupt[216] ^= 1
        raw_path.write_bytes(corrupt)
        status, _ = invoke_normalizer(raw_path, output_path)
        assert status == 2
        envelope = json.loads(output_path.read_text(encoding="utf-8"))
        assert envelope["normalization_status"] == "rejected"
        assert envelope["raw_hex"] == bytes(corrupt).hex()
        assert envelope["raw_sha256"] == hashlib.sha256(corrupt).hexdigest()
        status, stdout = invoke_normalizer(raw_path, None)
        assert status == 2
        assert json.loads(stdout)["raw_hex"] == bytes(corrupt).hex()

        truncated = root / "truncated.bin"
        truncated_data = make_v2_record()[:100]
        truncated.write_bytes(truncated_data)
        truncated_output = root / "truncated.json"
        status, _ = invoke_normalizer(truncated, truncated_output)
        assert status == 2
        truncated_envelope = json.loads(truncated_output.read_text(encoding="utf-8"))
        assert truncated_envelope["raw_hex"] == truncated_data.hex()
        assert "raw size mismatch" in truncated_envelope["error"]

        original = raw_path.read_bytes()
        status, _ = invoke_normalizer(raw_path, raw_path)
        assert status == 2
        assert raw_path.read_bytes() == original

        hardlink = root / "capture-hardlink.bin"
        os.link(raw_path, hardlink)
        status, _ = invoke_normalizer(raw_path, hardlink)
        assert status == 2
        assert raw_path.read_bytes() == original
        assert hardlink.read_bytes() == original

        manifest_path = root / "manifest.json"
        manifest_path.write_text("{}\n", encoding="utf-8")
        manifest_original = manifest_path.read_bytes()
        status, _ = invoke_normalizer(raw_path, manifest_path, manifest_path)
        assert status == 2
        assert manifest_path.read_bytes() == manifest_original
        manifest_hardlink = root / "manifest-hardlink.json"
        os.link(manifest_path, manifest_hardlink)
        status, _ = invoke_normalizer(raw_path, manifest_hardlink, manifest_path)
        assert status == 2
        assert manifest_path.read_bytes() == manifest_original
        assert manifest_hardlink.read_bytes() == manifest_original

def test_leaf_contract():
    sample=(0x00807821,0x3C09BC60,0x40084800,0xADE80000,0x8D2A0000,0xADEA0004,0x40084800,0xADE80008,0x40086000,0xADE8000C,0x40086800,0xADE80010,0x70080024,0xADE80014,0x03E00008,0)
    INSPECT.validate_sample_words(sample)
    bad=list(sample); bad[1]=0x3C09BC61
    try: INSPECT.validate_sample_words(tuple(bad))
    except INSPECT.InspectionError: pass
    else: raise AssertionError("sample base mutation accepted")
    bad=list(sample); bad[4]=0xAD2A0004
    try: INSPECT.validate_sample_words(tuple(bad))
    except INSPECT.InspectionError: pass
    else: raise AssertionError("sample load mutation accepted")
    try: INSPECT.forbid_words((0x70080026,))
    except INSPECT.InspectionError as error:
        assert "MTIC" in str(error)
    else: raise AssertionError("MTIC interrupt latch write accepted")
    INSPECT.validate_busy_words((0x10800004,0,0x2484FFFF,0x1480FFFD,0,0x03E00008,0))

def test_logical_source_digest():
    profile=HERE.parents[2]/"docs"/"hardware-results"/"PSP-1000-660ME-20260728.profile.json"
    sources=[HERE/name for name in ("main.c","systemtime_read_sequence.S","exports.exp","Makefile","generate_build_id.py","inspect_systemtime_read_probe.py","normalize_systemtime_read_probe.py","test_systemtime_read_probe.py","README.md")]+[HERE.parent/"llsc_local"/"inspect_llsc_probe.py",HERE.parent/"metadata_handshake"/"inspect_metadata_handshake.py",profile]
    expected=BUILD.source_digest(sources,profile); old=pathlib.Path.cwd()
    try:
        os.chdir(HERE); relative=[pathlib.Path(path.name) for path in sources[:9]]+[pathlib.Path("../llsc_local/inspect_llsc_probe.py"),pathlib.Path("../metadata_handshake/inspect_metadata_handshake.py"),pathlib.Path("../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json")]
        assert BUILD.source_digest(relative,relative[-1])==expected; assert BUILD.source_digest(list(reversed(relative)),relative[-1])==expected
    finally: os.chdir(old)

def main():
    test_v1_preserved(); test_v2_normalizer_rate_guard(); test_failure_envelope_and_output_alias_guards(); test_leaf_contract(); test_logical_source_digest(); print("systemtime-read host fixtures passed")
if __name__=="__main__": main()
