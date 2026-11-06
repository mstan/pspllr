# SPDX-License-Identifier: GPL-3.0-only
"""Filesystem/identity controls. Fake runtime results are explicit driver doubles.

These tests never launch PSP, parse PPREPLAY events, or claim native replay parity.
"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import replay_diagnostic as replay


class ReplayDiagnosticTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="pspllr-replay-control-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.capture = self.root / "capture"
        self.capture.mkdir()
        self.exe = self.root / "PSPLLR.exe"
        self.exe.write_bytes(b"explicit-runtime-driver-double")
        self.image = self.root / "input.iso"
        self.image.write_bytes(b"owned-image-control")
        self.output = self.root / "fresh-replay"
        files = {
            "record-session.json": json.dumps(dict(schema="pspllr.session.v1", cpu_policy="aot-with-residual", services="native-adopted", image="old-private/image.iso", config="old-private/settings.ini", mod_config="old-private/owner-mods.json", memstick="old-private/saves", nand="old-private/nand", cpu_report="old-private/cpu.json", entry_report="old-private/entry.json", graphics="d3d11", debugger_port=12345, press="1:16384:2", screenshots="2:old-private/screen.png", dump_audio="old-private/audio.wav", diagnostic_mode="record", diagnostic_record="old-private/diagnostics")).encode(),
            "events.pprec": b"explicit-unparsed-PPREPLAY-driver-fixture",
            "checkpoints.jsonl": b'{"explicit":"unparsed-driver-fixture"}\n',
            "initial/settings.ini": b"[SystemParam]\nPSPModel=0\n[Sound]\nEnable=True\n",
            "initial/mod-selection.json": b'{"schema":"pspllr.mod-selection.v1","target":"mhx-ulus10068-v1.01","resizable":true,"internal_resolution":2,"supersampling":1,"widescreen":true,"aspect":"32:9","input":{"source":"gamepad","gamepad_index":2}}\n',
            "initial/memstick/PSP/SAVEDATA/progress.bin": b"preserve-owner-progress",
            "initial/nand/flash1/registry.bin": b"private-nand-control",
        }
        for name, data in files.items():
            target = self.capture / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        self.manifest = dict(schema=replay.SCHEMA, policy=replay.POLICY, status="complete", reason="", origin="boot", event_format="PPREPLAY-2", rtc_origin=123, frame_end=2, guest_us_end=33333, checkpoint=dict(kind="sampled-ram-v1", bytes_per_frame=16384, full_machine=False), identity=dict(executable=replay.fingerprint(self.exe), image=replay.fingerprint(self.image), settings=replay.fingerprint(self.capture / "initial/settings.ini"), mods=replay.fingerprint(self.capture / "initial/mod-selection.json"), runtime="a" * 64, model="PSP1000", cpu_policy="aot-with-residual", backends=replay.BACKENDS.copy()), files=[])
        self.seal()

    def seal(self):
        self.manifest["files"] = [dict(path=q.relative_to(self.capture).as_posix(), **replay.fingerprint(q)) for q in sorted(self.capture.rglob("*")) if q.is_file() and q.name != "manifest.json"]
        (self.capture / "manifest.json").write_text(json.dumps(self.manifest), encoding="utf-8")

    def prepare(self, candidate=False):
        return replay.prepare(self.capture, self.exe, self.image, self.output, candidate)

    def result_driver(self, prepared, status="verified", exit_code=0, frames=2, guest_us=33333, mutate_image=False):
        def driver(command, **kwargs):
            self.assertEqual(command, prepared["command"])
            result = dict(schema=replay.RESULT, policy=replay.POLICY, status=status, reason="explicit driver double", candidate=prepared["candidate"], actual_executable=prepared["executable"], actual_runtime="a" * 64, frames=frames, guest_us=guest_us)
            (self.output / "native-result.json").write_text(json.dumps(result), encoding="utf-8")
            if mutate_image:
                self.image.write_bytes(b"changed-underneath-replay")
            return subprocess.CompletedProcess(command, exit_code)
        return driver

    def test_private_profile_input_source_and_settings_are_preserved(self):
        before = {q.relative_to(self.capture).as_posix(): q.read_bytes() for q in self.capture.rglob("*") if q.is_file()}
        prepared = self.prepare()
        session = json.loads((self.output / "session.json").read_bytes())
        self.assertFalse({"press", "screenshots", "dump_audio", "diagnostic_record"} & session.keys())
        self.assertEqual(session["diagnostic_mode"], "replay")
        self.assertEqual(session["debugger_port"], 0)
        for key in ("config", "mod_config", "nand", "memstick", "cpu_report", "entry_report", "diagnostic_replay", "diagnostic_result"):
            self.assertTrue(Path(session[key]).is_relative_to(self.output))
        self.assertEqual(prepared["env"]["PSPLLR_UNATTENDED"], "1")
        self.assertEqual(prepared["env"]["SDL_AUDIODRIVER"], "dummy")
        self.assertEqual((self.output / "settings.ini").read_bytes(), before["initial/settings.ini"])
        self.assertEqual((self.output / "mod-selection.json").read_bytes(), before["initial/mod-selection.json"])
        (self.output / "memstick/PSP/SAVEDATA/progress.bin").write_bytes(b"replay-only-progress")
        self.assertEqual(before, {q.relative_to(self.capture).as_posix(): q.read_bytes() for q in self.capture.rglob("*") if q.is_file()})

    def test_changed_or_forged_mod_snapshot_rejects_before_private_copy(self):
        original = (self.capture / "initial/mod-selection.json").read_bytes()
        (self.capture / "initial/mod-selection.json").write_bytes(original.replace(b'"32:9"', b'"16:9"'))
        for reseal in (False, True):
            with self.subTest(rehashed_files=reseal):
                if reseal:
                    self.seal()  # Rehashing a file cannot change its declared effective selection.
                with patch.object(replay, "copy_plain", side_effect=AssertionError("must reject before copy")):
                    with self.assertRaisesRegex(ValueError, "input changed|settings pin"):
                        self.prepare(candidate=True)
                self.assertFalse(self.output.exists())

    def test_wrong_image_rejected_before_creating_output(self):
        self.image.write_bytes(b"wrong-image")
        with self.assertRaisesRegex(ValueError, "ISO identity"):
            self.prepare()
        self.assertFalse(self.output.exists())

    def test_changed_build_needs_explicit_candidate_and_is_labelled(self):
        self.exe.write_bytes(b"a-candidate-runtime")
        with self.assertRaisesRegex(ValueError, "Executable identity"):
            self.prepare()
        prepared = self.prepare(candidate=True)
        result = replay.run(prepared, self.result_driver(prepared))
        self.assertEqual((result["status"], result["candidate"]), ("verified", True))
        self.assertNotEqual(result["executable"], self.manifest["identity"]["executable"])

    def test_traversal_and_case_collisions_do_not_escape(self):
        for path in ("../outside", "C:/outside", "initial/nand/../escape", "initial\\nand\\escape", "INITIAL/settings.ini"):
            with self.subTest(path=path):
                original = self.manifest["files"].copy()
                self.manifest["files"].append(dict(path=path, sha256="0" * 64, bytes=0))
                (self.capture / "manifest.json").write_text(json.dumps(self.manifest), encoding="utf-8")
                with self.assertRaises(ValueError):
                    self.prepare()
                self.assertFalse(self.output.exists())
                self.manifest["files"] = original

    def test_nested_link_rejected_without_reading_or_mutating_owner_file(self):
        owner = self.root / "owner.bin"
        owner.write_bytes(b"owner-control")
        link = self.capture / "initial/memstick/link.bin"
        try:
            link.symlink_to(owner)
        except OSError as error:
            self.skipTest(f"Symlink creation unavailable: {error}")
        self.seal()
        with self.assertRaisesRegex(ValueError, "Links/reparse"):
            self.prepare()
        self.assertEqual(owner.read_bytes(), b"owner-control")
        self.assertFalse(self.output.exists())

    def test_unlisted_file_and_changed_captured_input_rejected(self):
        unexpected = self.capture / "initial/memstick/unlisted.bin"
        unexpected.write_bytes(b"not-recorded")
        with self.assertRaisesRegex(ValueError, "inventory"):
            self.prepare()
        unexpected.unlink()
        (self.capture / "events.pprec").write_bytes(b"modified-event-stream")
        with patch.object(replay, "fingerprint", side_effect=AssertionError("must reject stat-size mismatch before hashing")):
            with self.assertRaisesRegex(ValueError, "input changed"):
                self.prepare()

    def test_oversized_manifest_is_rejected_before_JSON_allocation(self):
        (self.capture / "manifest.json").write_bytes(b" " * (replay.MAX_MANIFEST + 1))
        with patch.object(replay.json, "loads", side_effect=AssertionError("oversized JSON must not be parsed")):
            with self.assertRaisesRegex(ValueError, "256 KiB"):
                self.prepare()
        self.assertFalse(self.output.exists())

    def test_capture_budgets_are_checked_before_hashing_or_copy(self):
        original = self.manifest["files"]
        for kind in ("count", "file", "total"):
            with self.subTest(kind=kind):
                self.manifest["files"] = [dict(x) for x in original]
                if kind == "count":
                    self.manifest["files"] = [None] * (replay.MAX_FILES + 1)
                elif kind == "file":
                    self.manifest["files"][0]["bytes"] = replay.MAX_FILE + 1
                else:
                    for item in self.manifest["files"]:
                        item["bytes"] = replay.MAX_FILE
                (self.capture / "manifest.json").write_text(json.dumps(self.manifest), encoding="utf-8")
                with patch.object(replay, "fingerprint", side_effect=AssertionError("budget failure must precede hashing")):
                    with self.assertRaisesRegex(ValueError, "limit|budget"):
                        self.prepare()
                self.assertFalse(self.output.exists())
        self.manifest["files"] = original

    def test_inherited_test_configuration_is_not_replayed(self):
        with patch.dict(replay.os.environ, {"PSPRECOMP_WRONG": "1", "RT_WRONG": "1", "PSPWEB_WRONG": "1", "PSPLLR_WRONG": "1"}):
            prepared = self.prepare()
        self.assertFalse(any(key in prepared["env"] for key in ("PSPRECOMP_WRONG", "RT_WRONG", "PSPWEB_WRONG", "PSPLLR_WRONG")))

    def test_input_changed_during_copy_cannot_be_accepted(self):
        original = shutil.copyfileobj
        def changing_copy(source, target, *args, **kwargs):
            result = original(source, target, *args, **kwargs)
            if Path(source.name) == self.capture / "events.pprec":
                (self.capture / "events.pprec").write_bytes(b"racing-event-writer")
            return result
        with patch.object(shutil, "copyfileobj", changing_copy):
            with self.assertRaisesRegex(ValueError, "changed during copy"):
                self.prepare()

    def test_existing_output_and_state_baseline_are_preserved_and_rejected(self):
        self.output.mkdir()
        sentinel = self.output / "owner-progress.bin"
        sentinel.write_bytes(b"do-not-replace")
        with self.assertRaises(FileExistsError):
            self.prepare()
        self.assertEqual(sentinel.read_bytes(), b"do-not-replace")
        session = json.loads((self.capture / "record-session.json").read_bytes())
        session["state"] = "old-build-state.ppst"
        (self.capture / "record-session.json").write_text(json.dumps(session), encoding="utf-8")
        self.seal()
        with self.assertRaisesRegex(ValueError, "state baseline"):
            self.prepare(candidate=True)

    def test_incomplete_recording_is_not_a_replay_baseline(self):
        self.manifest["status"] = "incomplete"
        self.seal()
        with self.assertRaisesRegex(ValueError, "complete boot-origin"):
            self.prepare(candidate=True)

    def test_native_disposition_not_process_exit_alone_decides(self):
        prepared = self.prepare()
        result = replay.run(prepared, self.result_driver(prepared, status="diverged", exit_code=3))
        self.assertEqual(result["status"], "diverged")

    def test_early_success_and_external_input_mutation_never_verify(self):
        prepared = self.prepare()
        result = replay.run(prepared, self.result_driver(prepared, frames=1))
        self.assertEqual(result["status"], "error")
        (self.output / "replay.log").unlink()
        result = replay.run(prepared, self.result_driver(prepared, guest_us=33332))
        self.assertEqual(result["status"], "error")
        (self.output / "replay.log").unlink()
        result = replay.run(prepared, self.result_driver(prepared, mutate_image=True))
        self.assertEqual(result["status"], "error")
        self.assertIn("ISO changed", result["reason"])


class DrawableEventTest(unittest.TestCase):
    """Compile actual event admission/cursor bodies; all host/IO types are doubles.

    Opt-in for the existing reserved compiler environment. This does not create
    a window or validate a PSP frame, GPU resize, serializer, or checkpoint.
    """
    @unittest.skipUnless(os.environ.get("PSPLLR_REPLAY_CONTROL_CXX"), "Set reserved PSPLLR_REPLAY_CONTROL_CXX for tiny native event control")
    def test_actual_drawable_parser_cursor_and_all_consumed(self):
        import pspllr_playtest as native
        from game_runtime_policy_test import definition
        preamble = r'''
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <vector>
using u64_le=uint64_t;using u32_le=uint32_t;using s32_le=int32_t;
enum class ReplayAction:uint8_t {BUTTONS=0,ANALOG=1,FILE_RENAME=0x40,FILE_REMOVE=0x41,FILE_READ=0xc2,FILE_OPEN=0x43,FILE_SEEK=0x44,FILE_INFO=0xc5,FILE_LISTING=0xc6,MKDIR=0x47,RMDIR=0x48,FREESPACE=0x49,FILE_WRITE=0xca,FILE_READ_REQUEST=0x4c,CHNNLSV_CMD14=0x82,DRAWABLE=0x83,MASK_FILE=0x40,MASK_SIDEDATA=0x80};
#pragma pack(push,1)
// Production header layout and overload set; little-endian scalar aliases
// above are doubles. Keep both integer overloads to catch ambiguous payloads.
struct ReplayItemHeader {
 ReplayAction action;u64_le timestamp;
 union {u32_le buttons;uint8_t analog[2][2];u32_le result;u64_le result64;u32_le size;};
 ReplayItemHeader(ReplayAction a,uint64_t t) {memset(this,0,sizeof(*this));action=a;timestamp=t;}
 ReplayItemHeader(ReplayAction a,uint64_t t,uint32_t v):ReplayItemHeader(a,t) {result=v;}
 ReplayItemHeader(ReplayAction a,uint64_t t,uint64_t v):ReplayItemHeader(a,t) {result64=v;}
 ReplayItemHeader(ReplayAction a,uint64_t t,uint8_t v[2][2]):ReplayItemHeader(a,t) {memcpy(analog,v,sizeof(analog));}
};
#pragma pack(pop)
struct ReplayItem {ReplayItemHeader info;std::vector<uint8_t>data;ReplayItem(ReplayItemHeader h):info(h){}};
struct ReplayFileInfo{char filename[256];};constexpr int REPLAY_MAX_FILENAME=256,REPLAY_VERSION_MIN=1,REPLAY_VERSION_CURRENT=2;
enum class ReplayState{IDLE,SAVE,EXECUTE};std::atomic<ReplayState>replayState{ReplayState::IDLE};
std::vector<ReplayItem>replayItems;size_t replayCtrlPos=0,replayDiskPos=0;bool diskFailed=false;
namespace PspllrPlaytest{void Error(const char*){throw std::runtime_error("unexpected bounded-event failure");}}
void ReplayAbort();
'''
        abort = r'''
void ReplayAbort(){replayItems.clear();replayState=ReplayState::IDLE;replayDrawablePos=replayEntropyPos=replayCtrlPos=replayDiskPos=replayBufferedBytes=0;replayExecutingVersion=0;diskFailed=false;}
bool ReplayExecuteBlob(int version,const std::vector<uint8_t>&data){
'''
        cases = r'''
void Need(bool ok){if(!ok)throw std::runtime_error("drawable rejection/consumption control failed");}
std::vector<uint8_t> Blob(){std::vector<uint8_t>out;for(auto &item:replayItems){auto p=(const uint8_t*)&item.info;out.insert(out.end(),p,p+sizeof(item.info));out.insert(out.end(),item.data.begin(),item.data.end());}return out;}
struct Checkpoint{};bool started=true;uint64_t frames=2,presentationBoundary=3,lastUs=300;
struct WriterDouble{int pushes=0;bool lastFrame=true;bool Push(std::vector<uint8_t>&&data,const Checkpoint&,bool frame){if(data.empty())return false;++pushes;lastFrame=frame;return true;}}writer;
void ReplayFlushBlob(std::vector<uint8_t>*out){*out=Blob();replayItems.clear();}
@@FINAL_TAIL@@
int main(){try{
 static_assert(sizeof(ReplayItemHeader)==17,"wire header");
 replayState=ReplayState::SAVE;Need(ReplayRecordDrawable(0,960,544,100));Need(ReplayRecordDrawable(2,1920,540,300));auto good=Blob();
 Need(ReplayExecuteBlob(2,good));int w=0,h=0;
 Need(!ReplayDiagnosticConsumed());Need(ReplayNextDrawable(0,101,w,h,false)==-1&&replayDrawablePos==0);
 Need(ReplayNextDrawable(0,100,w,h,false)==1&&w==960&&h==544&&replayDrawablePos==0);
 Need(ReplayNextDrawable(0,100,w,h,true)==1);Need(!ReplayDiagnosticConsumed());
 Need(ReplayDiagnosticConsumed(true));Need(ReplayFinalDrawable(2,200,false));
 Need(!ReplayFinalDrawable(1,200,false)&&!ReplayFinalDrawable(2,301,false));
 Need(ReplayNextDrawable(1,200,w,h,false)==0);Need(ReplayNextDrawable(3,400,w,h,false)==-1);
 Need(ReplayNextDrawable(2,300,w,h,true)==1&&w==1920&&h==540);Need(ReplayDiagnosticConsumed());
 Need(!ReplayFinalDrawable(2,300,false));
 Need(ReplayExecuteBlob(2,good));replayItems.erase(replayItems.begin());
 Need(ReplayFinalDrawable(2,300,true));replayItems.emplace_back(ReplayItemHeader(ReplayAction::BUTTONS,300));
 Need(!ReplayFinalDrawable(2,300,true)); // A single real host tail cannot excuse input/IO.
 Need(!FlushRecordTail()&&writer.pushes==0);
 Need(ReplayExecuteBlob(2,good));replayItems.erase(replayItems.begin());
#if CONTROL_WINDOW
 Need(FlushRecordTail()&&writer.pushes==1&&!writer.lastFrame);
#else
 Need(!FlushRecordTail()&&writer.pushes==0); // Headless never requires/admits a host tail.
#endif
 Need(FlushRecordTail()); // Empty tail: shared normal Finish/state closure path.
 auto malformed=good;uint32_t zero=0;memcpy(malformed.data()+17+8,&zero,4);Need(!ReplayExecuteBlob(2,malformed));
 malformed=good;uint32_t big=8193;memcpy(malformed.data()+17+12,&big,4);Need(!ReplayExecuteBlob(2,malformed));
 malformed=good;uint32_t shortPayload=15;memcpy(malformed.data()+9,&shortPayload,4);Need(!ReplayExecuteBlob(2,malformed));
 malformed=good;uint64_t duplicate=0;memcpy(malformed.data()+33+17,&duplicate,8);Need(!ReplayExecuteBlob(2,malformed));
 Need(!ReplayExecuteBlob(1,good));good.pop_back();Need(!ReplayExecuteBlob(2,good));return 0;
}catch(...){return 1;}}
'''
        tail = definition((Path(native.__file__).with_name("playtest") / "PspllrPlaytest.inl").read_text(encoding="utf-8"), "static bool FlushRecordTail()")
        cases = cases.replace("@@FINAL_TAIL@@", tail.replace("@WINDOW@", "CONTROL_WINDOW"))
        source = preamble + native.HELPERS + abort + native.PARSE + "\n}\n" + native.DRAWABLE + cases
        variants = {
            "window": (1, source, True),
            "headless": (0, source, True),
            "omitted-drawable-drain": (1, source.replace("if(!allowFinalDrawable)for(size_t i=replayDrawablePos;", "if(false)for(size_t i=replayDrawablePos;", 1), False),
            "unrelated-tail-admitted": (1, source.replace("if(item.info.action!=ReplayAction::DRAWABLE){if(recording)return false;continue;}", "if(item.info.action!=ReplayAction::DRAWABLE){continue;}", 1), False),
            "wrong-time-admitted": (1, source.replace("if(item.info.timestamp!=t)return -1;", "if(false)return -1;", 1), False),
        }
        with tempfile.TemporaryDirectory(prefix="pspllr-drawable-control-") as directory:
            folder = Path(directory)
            for name, (window, code, expected) in variants.items():
                with self.subTest(name=name):
                    cpp, exe = folder / (name + ".cpp"), folder / (name + ".exe")
                    cpp.write_text("#define CONTROL_WINDOW " + str(window) + "\n" + code, encoding="utf-8")
                    result = subprocess.run([os.environ["PSPLLR_REPLAY_CONTROL_CXX"], "/nologo", "/std:c++17", "/EHsc", "/O2", str(cpp), "/Fe" + str(exe), "/Fo" + str(folder / (name + ".obj"))], cwd=folder, capture_output=True, text=True, timeout=90, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    result = subprocess.run([str(exe)], cwd=folder, capture_output=True, text=True, timeout=20, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
                    self.assertEqual(result.returncode == 0, expected, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
