"""Tests for the structural pre-kernel boot-layout derivation helper."""

from __future__ import annotations

import json
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[2]
FIRMWARE_ROOT = ROOT.parent / "dumps/firmware661/out"
PSPBTCNF = FIRMWARE_ROOT / "F0/kd/pspbtcnf.bin"
REBOOT = FIRMWARE_ROOT / "PSARDUMPER/reboot_01g.bin"
EXTRACT_ONLY_F0 = ROOT.parent / "dumps/firmware661/out_extract_only_from_DATA_PSAR_0x200/F0"
PREDECRYPT_PROFILE = ROOT / "profiles/01g-661-predecrypt.json"
STAGE3_NANDIPL = FIRMWARE_ROOT / "PSARDUMPER/stage3_nandipl_01g.bin"
STAGE3_NANDIPL_SHA256 = "88495418741143eabc1dea3a1c5a2604af8190424f5987ec2996f3e356d56dae"
MEMORY_PROTECTION_PROFILE = "stage3-01g-661-main-kernel-cf-v1"
COUNT_CLOCK_PROFILE = "psp-1000-main-active-count-functional-v1"
COUNT_CLOCK_RAW_SHA256 = "509c6bb9bccef5e123d3a5c90c36d72b9b5c7a88951517c84ab5b0b19a3a44c8"
COUNT_COMPARE_PROFILE = "interruptman-main-count-compare-functional-v1"
COUNT_COMPARE_EVIDENCE_MARKERS = (
    "Actual 6.61 InterruptMan reaches MTC0 Count",
    "0x88023f00 word 0x40804800",
    "MIPS PRA rev2.50",
    "staged reboot_01g.bin has no pre-kernel Count/Compare seed",
    "timer pending unknown",
    "equal/write-crossing timing remains unqualified",
)
CACHE8_PROFILE = "psp-1000-hw-cache8-20260907"
CACHE8_RAW_SHA256 = "a54b30badea5baf9f0bc6666c628ee770ebad86597200c2e05acd6c937846b73"
CACHE8_OFFSETS_PROFILE = "psp-1000-hw-cache8-unaligned-20260907"
CACHE8_OFFSETS_RAW_SHA256 = "00634e246a5adef9c7ae8639001ee93f2d1ec970e284f3d383e184879af2ba56"
CACHE1A_PROFILE = "psp-1000-hw-cache1a-20260907"
CACHE1A_RAW_SHA256 = "432f3083ec08ba6aeb90d06f5a8aa677928e0ddc9fdb7556078596da72d030d5"
CACHE1B_PROFILE = "psp-1000-hw-cache1b-20260907"
CACHE1B_RAW_SHA256 = "b59cfa9e2000f7cebf02eb033dd33d5342eac973498b882a16b568ce49f0fbe2"
CACHE1B_BFC_PROFILE = "psp-1000-hw-cache1b-bfc-miss-20260912"
CACHE1B_BFC_RAW_SHA256 = "579f6b3928fd0301c3ed380252db1db29275b02947ee1a32800fcc5d8c7631d9"
CACHE1B_BFC_PRX_SHA256 = "2e64b56ff04d933977e9f2f5c0c63565cde33d0ca135ef0254ad9cab96d1c060"
CACHE1B_MEMLMD_BUFFERS_PROFILE = "memlmd-01g-bfc-buffers-checked-miss-v1"
CACHE1B_MEMLMD_BUFFERS_EVIDENCE_MARKERS = (
    "HW-CACHE1B-BFC-001", "memlmd_02.c:161,167", "cleanup :448,450",
    "[0x280,0x310)", "[0x340,0x3f4)", "geometry and tag conclusion",
    "tag includes segment bits", "full containing line required to fit the configured initial_size",
    "no mapping, byte-knownness or seed-change claim",
)
KIRK_ASYNC_PROFILE = "psp-1000-hw-kirk-async-irq-20260912"
KIRK_ASYNC_RAW_SHA256 = "6e2b898322595e9b8f6e837f2fc0c6bcf96c266b52d32011904f0a951298a4ec"
KIRK_ASYNC_PRX_SHA256 = "abc49d99aa2f80a016e6349a538e957b518dac33af4f7504f1a59215189d891c"
KIRK_ASYNC_EVIDENCE_MARKERS = (
    "HW-KIRK-ASYNC-IRQ-001",
    KIRK_ASYNC_RAW_SHA256,
    KIRK_ASYNC_PRX_SHA256,
    "(status & 0xBDE00020 arm pattern) != 0",
    "bitwise clear (status &= ~written)",
    "refs/uofw/src/kd/memlmd/memlmd_02.c:16-26",
    "same-interface generalization",
    "HW-KIRK-BUSCLOCK-001",
)
KIRK_CMD17_NULL_DESTINATION_PROFILE = "psp-1000-hw-kirk-cmd17-null-destination-20260922"
KIRK_CMD17_NULL_DESTINATION_RAW_SHA256 = "31c4834a6557bddd1fe6dd666c894942287f0bf84e981334caeb579886ff4025"
KIRK_CMD17_NULL_DESTINATION_PRX_SHA256 = "359a6a066c926ebc235e274f1d9fed5f5bf95f488ea620427a40c5d6b60ab0aa"
KIRK_CMD17_NULL_DESTINATION_EVIDENCE_MARKERS = (
    "HW-KIRK-CMD17-NULLDST-001",
    KIRK_CMD17_NULL_DESTINATION_RAW_SHA256,
    KIRK_CMD17_NULL_DESTINATION_PRX_SHA256,
    "eight rows",
    "all 256-byte source/output buffers unchanged",
    "memlmd_02.c:51,1080-1091,1199-1217",
    "kirk-rom.c:2471-2506",
    "does not directly",
    "guest 6.61",
    "no output mapping, byte-knownness or",
)
MTIC_STATUS_IE_PROFILE = "psp-1000-hw-mtic-status-ie-20260912"
MTIC_STATUS_IE_RAW_SHA256 = "219f696a7be4fecfaeec832cc3881f57d5d17911472e2a745e1ef9b1728156dc"
MTIC_STATUS_IE_PRX_SHA256 = "8a121b12ab160c97b042dd7d8a44783e7692ee0d989cfbf151c57e1116763db9"
MTIC_STATUS_IE_EVIDENCE_MARKERS = (
    "HW-MTIC-STATUS-IE-001",
    MTIC_STATUS_IE_RAW_SHA256,
    MTIC_STATUS_IE_PRX_SHA256,
    "MFIC/MTIC rd=0 is CP0 Status bit 0",
    "108/108 Status.IE == MFIC pairs",
    "eret, pending-IP interaction",
)
NMI_INIT_PROFILE = "exceptionman-01g-nmi-init-ack-v1"
BUS_CLOCK_PROFILE = "memlmd-01g-bus-clock-storage-v1"
INTC_INIT_PROFILE = "interruptman-01g-intc-init-v1"
INTC_INIT_EVIDENCE_MARKERS = (
    "0b715829dc182a473375be2f8fe2a0e1120aaf037a1b13fcf653aa18d9ff2c5f",
    "docs/INTC_INIT_RESULTS.md", "BC300008=2000000f",
    "BC300018=0", "BC300028=0", "initial state unknown",
    "Main kernel", "no LL", "valid disabled IRQ latch",
    "no pending exception or EXL/ERL", "no reset", "readback",
    "interrupt delivery claim")
EXCEPTION_CONTROL_PROFILE = "exceptionman-main-cop0-init-v1"
EXCEPTION_CONTROL_EVIDENCE = (
    "actual 6.61 ExceptionMan PRX SHA256 "
    "0565eb11300b53f2c75c92bb5dc76f5e9a398605bcacd5652ca779ca530adf83; "
    "uOFW source ownership of the first firmware writes to Main COP0 control 25 zero, "
    "control 9 NMI handler, control 18 NMI table, and data 25 exception entry; "
    "control/data validity remains false until the guest writes; compiled dispatch is "
    "disabled while this profile is bound; other COP0 controls and unqualified states "
    "reject; live PSPLink consistency snapshot CXC9=0x880214f8 CXC18=0x88022c48 "
    "CXC25=0x00000000 MXC25=0x88021440 SHA256 "
    "a23c5679de1976b41586f02308329389c2ec913bea5bc511bc4dbcdeeb0d340c; "
    "consistency only, not reset or write-hazard measurement; no NMI behavior claim"
)
INTERRUPT_CONTROL_PROFILE = "interruptman-main-cop0-init-v1"
INTERRUPT_CONTROL_EVIDENCE = (
    "actual 6.61 InterruptMan PRX SHA256 "
    "0b715829dc182a473375be2f8fe2a0e1120aaf037a1b13fcf653aa18d9ff2c5f; "
    "docs/INTERRUPT_CONTROL_RESULTS.md; source-compatible Main COP0 control14 SP_KERNEL "
    "and control15 zero user-stack storage; qualified for Main kernel execution, no live LL, "
    "valid disabled interrupt-control latch at instruction time, and no pending exception or EXL/ERL; live "
    "CP0 read consistency is evidence only, not reset state; no write-hazard, write-mask, "
    "readback, interrupt delivery or full interrupt-controller claim"
)
STATUS_IM_PROFILE = "interruptman-main-cp0-status-im-v1"
STATUS_IM_EVIDENCE_MARKERS = (
    "HW-CP0-STATUS-IM-20260908",
    "da837e824be02fa5024befefc8eb0390d7c012863041482059d34260c5654b3a",
    "docs/CP0_STATUS_IM_RESULTS.md",
    "docs/hardware-results/HW-CP0-STATUS-IM-20260908.json",
    "6.61 InterruptMan-owned source path", "PSP-1000 6.60ME hardware",
    "(old & 0xffff00ff) | 0x400", "old | 0x8000",
    "explicit disabled IRQ latch", "no IRQ delivery", "Count/Compare",
    "user or ME claim")
INTERRUPT_DISPATCH_PROFILE = "interruptman-01g-interrupt-dispatch-v1"


def read_u32(data: bytes, offset: int) -> int:
    return int.from_bytes(data[offset:offset + 4], "little")


def sign_extend16(value: int) -> int:
    value &= 0xFFFF
    return value - 0x10000 if value & 0x8000 else value


def decode_lui_addiu(data: bytes, base: int, lui_address: int, addiu_address: int) -> int:
    lui = read_u32(data, lui_address - base)
    addiu = read_u32(data, addiu_address - base)
    if (lui >> 26) != 0x0F or (addiu >> 26) != 0x09:
        raise RuntimeError("BSS-boundary address pair is no longer LUI/ADDIU")
    register = (lui >> 16) & 0x1F
    if ((addiu >> 21) & 0x1F) != register or ((addiu >> 16) & 0x1F) != register:
        raise RuntimeError("BSS-boundary address pair changed register")
    return (((lui & 0xFFFF) << 16) + sign_extend16(addiu)) & 0xFFFFFFFF


def run_derivation(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(ROOT / "tools/boot/derive_boot_layout.py"), *args],
        cwd=ROOT,
        text=True,
        capture_output=True,
        check=False,
    )



def run_boot_prepare(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(ROOT / "tools/boot/run_boot.py"), "--prepare-only", *args],
        cwd=ROOT,
        text=True,
        capture_output=True,
        check=False,
    )


def run_postipl_seed(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(ROOT / "tools/boot/derive_postipl_seed.py"), *args],
        cwd=ROOT,
        text=True,
        capture_output=True,
        check=False,
    )


def copy_selected_predecrypt_modules(destination: Path) -> None:
    profile = json.loads(PREDECRYPT_PROFILE.read_text(encoding="utf-8"))
    for record in profile["selected_vsh_modules"]:
        relative = record["path"].lstrip("/")
        target = destination / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(EXTRACT_ONLY_F0 / relative, target)


def main() -> int:
    if not PSPBTCNF.is_file() or not REBOOT.is_file():
        print("locked firmware unavailable; boot layout derivation NOT VALIDATED")
        return 77

    with tempfile.TemporaryDirectory(prefix="psprecomp-boot-layout-") as directory:
        output = Path(directory) / "recipe.json"
        completed = subprocess.run(
            [sys.executable, str(ROOT / "tools/boot/derive_boot_layout.py"),
             "--output", str(output)],
            cwd=ROOT,
            text=True,
            capture_output=True,
            check=False,
        )
        if completed.returncode != 0:
            raise RuntimeError(completed.stderr)
        recipe = json.loads(output.read_text(encoding="utf-8"))

    if recipe["schema"] != "psprecomp.boot-layout.v1":
        raise RuntimeError("unexpected boot-layout schema")
    if recipe["enabled_as_default"]:
        raise RuntimeError("incomplete structural recipe must not be enabled by default")
    if recipe["review_status"] != "structural_pending_runtime_boundary_input_installation":
        raise RuntimeError("recipe must remain pending until runtime boundary inputs are reproduced")
    if recipe["recipe"] != "01g-661-reboot-sysmem-loadcore-producer-v1":
        raise RuntimeError("unexpected recipe name")

    reboot = REBOOT.read_bytes()
    bss_start = decode_lui_addiu(reboot, 0x88600000, 0x8860298C, 0x88602990)
    bss_end = decode_lui_addiu(reboot, 0x88600000, 0x88602994, 0x88602998)
    if (bss_start, bss_end, bss_end - bss_start) != (0x88612E40, 0x886399A1, 0x26B61):
        raise RuntimeError("independent signed ADDIU decode of reboot BSS bounds changed")
    if recipe["raw_reboot_derivations"]["bss_clear"]["end"] != "0x886399a1":
        raise RuntimeError("helper did not preserve signed ADDIU decode for BSS end")
    if recipe["local_reboot_store_destinations"]["bss_clear_end"] != "0x886399a1":
        raise RuntimeError("local reboot BSS clear end is wrong")

    btcnf = PSPBTCNF.read_bytes()
    expected_header = {
        "magic": 0x0F803001,
        "devkit": 0x06060110,
        "mode_offset": 0x40,
        "mode_count": 7,
        "module_offset": 0x120,
        "module_count": 76,
        "string_offset": 0xAA0,
        "end_offset": 0xFD0,
    }
    actual_header = {
        "magic": read_u32(btcnf, 0x00),
        "devkit": read_u32(btcnf, 0x04),
        "mode_offset": read_u32(btcnf, 0x10),
        "mode_count": read_u32(btcnf, 0x14),
        "module_offset": read_u32(btcnf, 0x20),
        "module_count": read_u32(btcnf, 0x24),
        "string_offset": read_u32(btcnf, 0x30),
        "end_offset": read_u32(btcnf, 0x34),
    }
    if actual_header != expected_header:
        raise RuntimeError(f"independent pspbtcnf header parse changed: {actual_header!r}")

    mode0 = [read_u32(btcnf, 0x40 + i * 4) for i in range(8)]
    if mode0 != [76, 1, 2, 0, 0, 0, 0, 0]:
        raise RuntimeError(f"unexpected VSH mode record: {mode0!r}")
    if btcnf[expected_header["string_offset"]] != 0:
        raise RuntimeError("pspbtcnf string-pool sentinel moved")
    first_real_string_end = btcnf.index(0, expected_header["string_offset"] + 1)
    first_real_string = btcnf[expected_header["string_offset"] + 1:first_real_string_end].decode("ascii")
    if first_real_string != "/kd/sysmem.prx":
        raise RuntimeError(f"unexpected first pspbtcnf string: {first_real_string!r}")
    config = recipe["raw_reboot_derivations"]["config_file_destination"]
    if config["address"] != "0x88613370" or config["copied_mode_string"] != "/kd/sysmem.prx":
        raise RuntimeError(f"unexpected reboot config destination derivation: {config!r}")
    if recipe["reboot_info_fields"]["+0x38 configFile"] != "0x88613370":
        raise RuntimeError("reboot_info+0x38 must point at the copied config destination")
    selected = 0
    for index in range(expected_header["module_count"]):
        flags = read_u32(btcnf, expected_header["module_offset"] + index * 0x20 + 8)
        if flags & 1:
            selected += 1
    if selected != 61 or recipe["selected_mode"]["selected_descriptor_count"] != 61:
        raise RuntimeError("VSH selected descriptor count changed")

    descriptors = recipe["boot_module_descriptors"]
    first, second, last = descriptors[0], descriptors[1], descriptors[-1]
    if (first["psp_path"], first["raw_size"], first["attr"], first["buffer_address"]) != (
            "/kd/sysmem.prx", 87956, "0x00000100", "0x88800000"):
        raise RuntimeError(f"unexpected SysMem descriptor: {first!r}")
    if first["raw_magic"] != "ELF" or first["raw_input_contract"].find("known negative") < 0:
        raise RuntimeError(f"SysMem descriptor must record the current decrypted-ELF negative input: {first!r}")
    if (second["psp_path"], second["raw_size"], second["attr"], second["buffer_address"]) != (
            "/kd/loadcore.prx", 36580, "0x00000100", "0x888157c0"):
        raise RuntimeError(f"unexpected LoadCore descriptor: {second!r}")
    if second["raw_magic"] != "ELF":
        raise RuntimeError(f"LoadCore descriptor must record current decrypted ELF input: {second!r}")
    if last["psp_path"] != "/vsh/module/vshmain.prx" or last["attr"] != "0x00000103":
        raise RuntimeError(f"unexpected final VSH descriptor: {last!r}")
    if (read_u32(btcnf, expected_header["module_offset"] + descriptors[-1]["source_index"] * 0x20 + 8) & 0x00FF0000) != 0x00040000:
        raise RuntimeError("independent descriptor class-mask check changed")
    if any("dummy_anchor" in item["psp_path"] for item in descriptors):
        raise RuntimeError("VSH descriptors should not include non-selected dummy anchors")

    contract = recipe["module_input_contract"]
    if not contract["current_raw_elf_module_buffers_known_negative"]:
        raise RuntimeError("current Flash0 module buffers must be marked as a known-negative producer input")
    if contract["observed_negative_frontier"]["reset_error"] != "0x80020148":
        raise RuntimeError(f"unexpected raw-ELF negative frontier: {contract!r}")
    if contract["accepted_wrappers"] != ["~PSP"]:
        raise RuntimeError(f"unexpected reboot wrapper contract: {contract!r}")
    if contract["known_rejected_wrappers"] != ["~SCE"]:
        raise RuntimeError(f"unexpected reboot known-rejected wrapper class: {contract!r}")
    encrypted = recipe["available_encrypted_sources"]
    data_psar = encrypted["data_psar"]
    if data_psar["present"]:
        if (data_psar["size"], data_psar["sha256"], data_psar["first16"]) != (
                26849168,
                "128dd3ef81f4ee09bf771222bae5027d90cea575deab38bd154c64c18a1a98c4",
                "d5ffd30469c2611022e6ecd83669925c"):
            raise RuntimeError(f"unexpected DATA.PSAR inventory: {data_psar!r}")
        if data_psar["magic"] != "unknown:d5ffd304" or data_psar["literal_magic_scan"]["~PSP"] != -1:
            raise RuntimeError(f"DATA.PSAR must remain recorded as not directly usable ~PSP input: {data_psar!r}")
        if (data_psar["psar_payload_offset"], data_psar["psar_payload_size"], data_psar["psar_payload_sha256"], data_psar["psar_payload_first16"]) != (
                "0x200", 26848656,
                "0fdd5915d48a30a8b5d6f32bc343b5cc1c153c9fc8f03050cd641f9bac0189aa",
                "505341520300000070ad990101000000"):
            raise RuntimeError(f"DATA.PSAR payload inventory changed: {data_psar!r}")
    tables = encrypted["psardumper_file_tables"]
    if not any(table.get("references_sysmem") and table.get("references_loadcore") for table in tables):
        raise RuntimeError("PSARDUMPER file tables must identify SysMem and LoadCore numeric PSAR records")
    if encrypted["file_table_module_numbers"]["flash0:/kd/sysmem.prx"] != "00481":
        raise RuntimeError("SysMem PSAR file-table number changed")
    official = encrypted["official_sony_661_eboot"]
    if (official["md5"], official["sha256"], official["psar_offset"], official["psar_payload_sha256"]) != (
            "6be8878f475ac5b1a499b95ab2f7d301",
            "dc23a6dabdaed40bbfaad811d1f170346b911ba9750478fe5928d9f10c94f552",
            "0x577635",
            "0fdd5915d48a30a8b5d6f32bc343b5cc1c153c9fc8f03050cd641f9bac0189aa"):
        raise RuntimeError(f"official EBOOT provenance changed: {official!r}")
    extracted = encrypted["extract_only_flash0"]
    if extracted["present"]:
        sample_magic = {sample["path"].replace("\\", "/").split("/F0/")[-1]: sample.get("magic")
                        for sample in extracted["samples"] if sample["present"]}
        if sample_magic.get("kd/sysmem.prx") != "~PSP" or sample_magic.get("kd/loadcore.prx") != "~PSP":
            raise RuntimeError(f"extraction-only samples are not valid wrappers: {extracted!r}")
        predecrypt = extracted["predecrypt_profile"]
        if (not predecrypt.get("valid") or predecrypt.get("selected_count") != 61 or
                predecrypt.get("flash0_file_count") != 404 or
                predecrypt.get("sha256") != "dbfcb8aa350f8e972ecb43e9ecc5b33b9aaef7eaef93926cd11cb1efcbf3fa2b"):
            raise RuntimeError(f"pre-decrypt profile inventory is not bound to the recovered source: {predecrypt!r}")
        if (predecrypt["source_data_psar_sha256"], predecrypt["psar_payload_sha256"],
                predecrypt["pspdecrypt_tool_sha256"], predecrypt["locked_decrypted_profile_digest"]) != (
                "128dd3ef81f4ee09bf771222bae5027d90cea575deab38bd154c64c18a1a98c4",
                "0fdd5915d48a30a8b5d6f32bc343b5cc1c153c9fc8f03050cd641f9bac0189aa",
                "1a061869bf8ca94c561f7b9b86dd24a9ee60dfb034c6e86d099c01f339893391",
                "6455c6dac80a433559beb42b43ca85fddbcf243f12acbb9213980e62d6bd787d"):
            raise RuntimeError(f"pre-decrypt profile provenance changed: {predecrypt!r}")
    pspdecrypt = encrypted["pspdecrypt"]
    if not pspdecrypt["exe"]["present"]:
        raise RuntimeError("pspdecrypt.exe is required to document the extraction-only path")
    if not pspdecrypt["main_source"]["matches"] or not pspdecrypt["psar_source"]["matches"]:
        raise RuntimeError("pspdecrypt extraction-only source evidence is missing")

    sysmem_words = {
        int(item["offset"], 16): item["value"]
        for item in recipe["expected_reboot_store_map"]["sysMemOpt_words_before_SysMem_callback"]
    }
    expected_sysmem = {
        0x00: "0x00000000",
        0x04: "0x88000000",
        0x08: "0x00000000",
        0x0C: "0x00000003",
        0x10: "0x00000006",
        0x14: "0x00000000",
        0x18: "0x00000002",
        0x50: "0x88604e84",
        0x54: "0x00008ee4",
        0x58: "0x886134f0",
        0x60: "0x02000000",
        0x64: "0x00000000",
    }
    for offset, value in expected_sysmem.items():
        if sysmem_words[offset] != value:
            raise RuntimeError(f"unexpected sysMemOpt {offset:#x}: {sysmem_words[offset]}")

    audit = recipe["boundary_prerequisite_audit"]["required_before_entry_0x88605088"]
    required_kinds = {item["kind"] for item in audit}
    if not {"zeroed_reboot_bss", "loader_callback_globals", "raw_module_buffers"} <= required_kinds:
        raise RuntimeError("boundary prerequisite audit is incomplete")
    callback_item = next(item for item in audit if item["kind"] == "loader_callback_globals")
    callback_writes = [(item["address"], item["value"]) for item in callback_item["writes"]]
    if callback_writes != [
            ("0x88612b88", "0x88600d3c"),
            ("0x88612b8c", "0x88601620"),
            ("0x88612b90", "0x8860178c"),
            ("0x88612b94", "0x88601844"),
            ("0x88612b98", "0x88601858")]:
        raise RuntimeError(f"unexpected loader callback globals: {callback_writes!r}")

    native_records = recipe["native_runtime_integration_record_v1"]["records"]
    native_kinds = [record["kind"] for record in native_records]
    if native_kinds != [
            "raw_image", "generated_struct_layout", "zero_fill",
            "generated_word_writes", "flash0_module_buffers"]:
        raise RuntimeError(f"unexpected producer native record kinds: {native_kinds!r}")
    if any(record["kind"] == "prx" for record in native_records):
        raise RuntimeError("producer runtime records must not preinstall relocated PRX output")
    flash0_record = next(record for record in native_records if record["kind"] == "flash0_module_buffers")
    if flash0_record.get("known_negative") is not True or flash0_record.get("expected_by_reboot") != "~PSP wrapper bytes":
        raise RuntimeError(f"flash0 module record must be explicit known-negative evidence: {flash0_record!r}")
    if flash0_record.get("known_rejected_source_class") != "~SCE":
        raise RuntimeError(f"flash0 module record must retain known-rejected ~SCE evidence: {flash0_record!r}")
    struct_layout = next(record for record in native_records if record["kind"] == "generated_struct_layout")
    struct_names = {item["name"] for item in struct_layout["guest_ranges"]}
    if "config_file_destination" not in struct_names:
        raise RuntimeError("producer layout must include the copied config destination")
    protect_layout = next(item for item in struct_layout["guest_ranges"] if item["name"] == "protect_entries")
    if protect_layout["size"] != 0 or protect_layout.get("enabled") is not False:
        raise RuntimeError(f"protect entries must remain disabled pending stride audit: {protect_layout!r}")
    zero_fill = next(record for record in native_records if record["kind"] == "zero_fill")
    if zero_fill["guest_address"] != "0x88612e40" or zero_fill["size"] != 0x26B61:
        raise RuntimeError(f"unexpected BSS zero-fill record: {zero_fill!r}")
    seed_writes = next(record for record in native_records if record["kind"] == "generated_word_writes")
    if ("0x88612b88", "0x88600d3c") not in [
            (item["address"], item["value"]) for item in seed_writes["writes"]]:
        raise RuntimeError("native seed32 records do not include loader callback globals")
    prx_records = recipe["isolated_debug_prx_records_v1"]
    if len(prx_records) != 2:
        raise RuntimeError("expected exactly two isolated debug prx records")
    if not all("expected_flat_segment_sha256" in record for record in prx_records):
        raise RuntimeError("isolated debug prx records must use the flat relocated segment digest oracle")
    if not all(record["manifest_line"].startswith("prx ") for record in prx_records):
        raise RuntimeError("isolated debug prx records must include proposed manifest lines")
    if any("\\" in record["manifest_line"] for record in prx_records):
        raise RuntimeError("isolated debug manifest lines must use forward-slash paths for std::quoted")
    if not all('"' in record["manifest_line"] and record["path"].replace("\\", "/") in record["manifest_line"] for record in prx_records):
        raise RuntimeError("isolated debug manifest lines must quote absolute forward-slash paths")
    if any("relocated" in record.get("path", "").lower() for record in native_records):
        raise RuntimeError("native records must not reference relocated firmware copies")

    if EXTRACT_ONLY_F0.is_dir():
        with tempfile.TemporaryDirectory(prefix="psprecomp-boot-layout-encrypted-") as directory:
            encrypted_output = Path(directory) / "recipe.json"
            completed = subprocess.run(
                [sys.executable, str(ROOT / "tools/boot/derive_boot_layout.py"),
                 "--module-input-root", str(EXTRACT_ONLY_F0),
                 "--output", str(encrypted_output)],
                cwd=ROOT,
                text=True,
                capture_output=True,
                check=False,
            )
            if completed.returncode != 0:
                raise RuntimeError(completed.stderr)
            encrypted_recipe = json.loads(encrypted_output.read_text(encoding="utf-8"))
        encrypted_contract = encrypted_recipe["module_input_contract"]
        if encrypted_contract["current_raw_elf_module_buffers_known_negative"]:
            raise RuntimeError("verified extraction-only module root must not be marked as raw-ELF negative")
        if encrypted_contract["valid_predecrypt_input_status"] != "format_and_provenance_valid_predecrypt_module_inputs_available":
            raise RuntimeError(f"unexpected encrypted module root status: {encrypted_contract!r}")
        binding = encrypted_contract["predecrypt_profile_binding"]
        if not binding["exact_selected_match"] or binding["selected_verified_count"] != 61:
            raise RuntimeError(f"encrypted inputs were not bound to the pinned profile: {binding!r}")
        if binding["profile_sha256"] != "dbfcb8aa350f8e972ecb43e9ecc5b33b9aaef7eaef93926cd11cb1efcbf3fa2b":
            raise RuntimeError(f"runtime evidence is missing pinned pre-decrypt profile digest: {binding!r}")
        if encrypted_contract["crypto_frontier"]["status"] != "format_valid_wrappers_reach_pre_KIRK_cache_maintenance_cmd8_contract_unresolved":
            raise RuntimeError(f"encrypted recipe must retain unresolved KIRK frontier evidence: {encrypted_contract!r}")
        encrypted_first, encrypted_second = encrypted_recipe["boot_module_descriptors"][:2]
        if (encrypted_first["raw_magic"], encrypted_first["raw_size"], encrypted_first["raw_sha256"]) != (
                "~PSP", 42592, "4eafd5dbc4c1e671074fb80eb00098d62b0b03f6e2b9b22e466bb88f3db0b8d4"):
            raise RuntimeError(f"unexpected encrypted SysMem descriptor: {encrypted_first!r}")
        if (encrypted_second["raw_magic"], encrypted_second["raw_size"], encrypted_second["raw_sha256"]) != (
                "~PSP", 19264, "cc3793cba954bbf25ba4e1caa00f14daa4e048204ffcadb17c0be2fa99a5f581"):
            raise RuntimeError(f"unexpected encrypted LoadCore descriptor: {encrypted_second!r}")
        if encrypted_contract["selected_module_status"]["selected_present_count"] != 61:
            raise RuntimeError("encrypted module root must cover all selected VSH modules")


        with tempfile.TemporaryDirectory(prefix="psprecomp-boot-layout-personalized-runboot-") as directory:
            output_dir = Path(directory) / "boot"
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            image_lines = [line for line in manifest if line.startswith("image ")]
            personalized_lines = [line for line in manifest if line.startswith("personalized_image ")]
            if len(image_lines) != 1 or "reboot_01g.bin" not in image_lines[0]:
                raise RuntimeError(f"personalized run must keep only reboot as raw image: {image_lines!r}")
            if len(personalized_lines) != 61:
                raise RuntimeError(f"personalized run must personalize all selected modules: {len(personalized_lines)}")
            if not any(line.startswith("personalization ") for line in manifest):
                raise RuntimeError("personalized run did not emit a personalization seed record")
            kirk_lines = [line for line in manifest if line.startswith("kirk_runtime ")]
            if len(kirk_lines) != 1 or not kirk_lines[0].startswith("kirk_runtime 7 "):
                raise RuntimeError(f"personalized run did not emit the explicit KIRK runtime seed: {kirk_lines!r}")
            sha1_lines = [line for line in manifest if line.startswith("kirk_sha1_runtime ")]
            if len(sha1_lines) != 1 or not sha1_lines[0].startswith("kirk_sha1_runtime 7 "):
                raise RuntimeError("personalized run did not declare its command 11 timing assumption")
            mesh1 = hashlib.sha256(b"psprecomp.synthetic.kirk.mesh1.v1").digest()[:16].hex()
            mesh2 = hashlib.sha256(b"psprecomp.synthetic.kirk.mesh2.v1").digest()[:16].hex()
            personalization = evidence["personalization"]
            if (personalization["mesh1"], personalization["mesh2"],
                    personalization["xor_image_sha256"], personalization["xor0_offset"],
                    personalization["xor1_offset"]) != (
                    mesh1, mesh2,
                    "89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4",
                    0x12058, 0x12068):
                raise RuntimeError(f"unexpected personalization identity record: {personalization!r}")
            if evidence["public_module_input"] != "personalized" or evidence["personalized_module_count"] != 61:
                raise RuntimeError(f"personalized evidence did not record public mode/count: {evidence!r}")
            if evidence["kirk_runtime"]["latency_cycles"] != 7:
                raise RuntimeError(f"KIRK latency evidence missing: {evidence['kirk_runtime']!r}")
            if evidence["kirk_runtime"]["command11_latency_cycles"] != 7:
                raise RuntimeError("KIRK command 11 timing evidence missing")
            if evidence["module_input_contract"]["module_input_kind"] != "encrypted":
                raise RuntimeError("personalized mode must reuse the encrypted predecrypt inventory contract")
            if any(line.startswith("memory_protection_profile ") for line in manifest):
                raise RuntimeError("memory protection profile must remain opt-in")
            if "memory_protection_profile" in evidence:
                raise RuntimeError("default launcher evidence gained memory protection state")
            if "count_clock_profile" in evidence:
                raise RuntimeError("default launcher evidence gained Count clock state")
            if "count_compare_profile" in evidence:
                raise RuntimeError("default launcher evidence gained Count/Compare state")
            if "exception_control_profile" in evidence:
                raise RuntimeError("default launcher evidence gained Exception control state")
            if "interrupt_control_profile" in evidence:
                raise RuntimeError("default launcher evidence gained Interrupt control profile state")
            if "intc_init_profile" in evidence:
                raise RuntimeError("default launcher evidence gained INTC init state")
            if "cache8_profile" in evidence:
                raise RuntimeError("default launcher evidence gained CACHE8 state")
            if "cache1a_profile" in evidence:
                raise RuntimeError("default launcher evidence gained CACHE1A state")
            if "cache1b_profile" in evidence:
                raise RuntimeError("default launcher evidence gained CACHE1B state")
            if "cache1b_bfc_profile" in evidence:
                raise RuntimeError("default launcher evidence gained CACHE1B BFC state")
            if "kirk_async_profile" in evidence:
                raise RuntimeError("default launcher evidence gained KIRK async interface state")
            if "mtic_status_ie_profile" in evidence:
                raise RuntimeError("default launcher evidence gained MTIC/Status.IE latch state")
            if "nmi_init_profile" in evidence:
                raise RuntimeError("default launcher evidence gained NMI init state")
            if "bus_clock_profile" in evidence:
                raise RuntimeError("default launcher evidence gained bus-clock state")

        with tempfile.TemporaryDirectory(prefix="psprecomp-nmi-init-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--ram-configuration-seed", "0x30000001",
                "--nmi-init-profile", NMI_INIT_PROFILE,
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            nmi_lines = [line for line in manifest if line.startswith("nmi_init_profile ")]
            expected_line = f'nmi_init_profile "{NMI_INIT_PROFILE}"'
            if nmi_lines != [expected_line]:
                raise RuntimeError(f"launcher emitted unexpected NMI init manifest line: {nmi_lines!r}")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence.get("nmi_init_profile") != NMI_INIT_PROFILE:
                raise RuntimeError(f"launcher lost NMI init profile identity: {evidence!r}")
            if not evidence.get("nmi_init_evidence", "").strip():
                raise RuntimeError("launcher NMI init evidence is empty")
            for required in ("FFFFFFFF", "BC100004", "not measured reset state",
                             "readback", "NMI delivery remain unqualified"):
                if required not in evidence["nmi_init_evidence"]:
                    raise RuntimeError("launcher NMI init evidence lost qualification boundary")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejection_cases = [
                (["--nmi-init-profile", "unmeasured", "--ram-configuration-seed", "0x30000001"], "invalid choice"),
                (["--nmi-init-profile", "", "--ram-configuration-seed", "0x30000001"], "invalid choice"),
                (["--nmi-init-profile", NMI_INIT_PROFILE], "requires personalized reboot-producer and --ram-configuration-seed"),
                (["--recipe", "reboot-prefix", "--nmi-init-profile", NMI_INIT_PROFILE,
                  "--ram-configuration-seed", "0x30000001"], "--module-input personalized requires --recipe reboot-producer"),
                (["--module-input", "encrypted", "--nmi-init-profile", NMI_INIT_PROFILE,
                  "--ram-configuration-seed", "0x30000001"], "--kirk-latency-cycles is only valid with --recipe reboot-producer --module-input personalized"),
            ]
            for extra, message in rejection_cases:
                rejected = run_boot_prepare(
                    "--output-dir", str(output_dir),
                    "--recipe", "reboot-producer",
                    "--module-input", "personalized",
                    "--kirk-latency-cycles", "7",
                    *extra,
                )
                if rejected.returncode == 0 or message not in rejected.stderr.lower():
                    raise RuntimeError(f"launcher admitted invalid NMI init profile tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("NMI init rejection modified previous launcher output")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "exceptionman-01g-nmi-init-ack-v1")]' not in ps1 or
                    '[string]$NmiInitProfile' not in ps1 or
                    '"--nmi-init-profile", $NmiInitProfile' not in ps1):
                raise RuntimeError("PowerShell launcher does not expose/forward -NmiInitProfile")

        with tempfile.TemporaryDirectory(prefix="psprecomp-bus-clock-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            seed_evidence = (
                "explicit zero compatibility seed for memlmd bus-clock RMW; "
                "source-backed retained storage only; not hardware reset state")
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--ram-configuration-seed", "0x30000001",
                "--nmi-init-profile", NMI_INIT_PROFILE,
                "--bus-clock-profile", BUS_CLOCK_PROFILE,
                "--bus-clock-seed", "0",
                "--bus-clock-evidence", seed_evidence,
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            bus_clock_lines = [line for line in manifest if line.startswith("bus_clock ")]
            expected_line = f'bus_clock 0x00000000 "{seed_evidence}"'
            if bus_clock_lines != [expected_line]:
                raise RuntimeError(f"launcher emitted unexpected bus-clock manifest line: {bus_clock_lines!r}")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if (evidence.get("bus_clock_profile"), evidence.get("bus_clock_seed"),
                    evidence.get("bus_clock_evidence")) != (
                        BUS_CLOCK_PROFILE, "0x00000000", seed_evidence):
                raise RuntimeError(f"launcher lost bus-clock profile identity: {evidence!r}")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejection_cases = [
                (["--bus-clock-profile", "unmeasured", "--bus-clock-seed", "0",
                  "--bus-clock-evidence", seed_evidence], "invalid choice"),
                (["--bus-clock-profile", BUS_CLOCK_PROFILE, "--bus-clock-seed", "0"],
                 "must be supplied together"),
                (["--bus-clock-profile", BUS_CLOCK_PROFILE, "--bus-clock-evidence", seed_evidence],
                 "must be supplied together"),
                (["--bus-clock-seed", "0", "--bus-clock-evidence", seed_evidence],
                 "must be supplied together"),
                (["--bus-clock-profile", BUS_CLOCK_PROFILE, "--bus-clock-seed", "0",
                  "--bus-clock-evidence", seed_evidence],
                 "requires personalized reboot-producer"),
                (["--recipe", "reboot-producer", "--module-input", "personalized",
                  "--ram-configuration-seed", "0x30000001", "--bus-clock-profile",
                  BUS_CLOCK_PROFILE, "--bus-clock-seed", "0",
                  "--bus-clock-evidence", seed_evidence],
                 "requires personalized reboot-producer"),
            ]
            for extra, message in rejection_cases:
                rejected = run_boot_prepare(
                    "--output-dir", str(output_dir),
                    *extra,
                )
                if rejected.returncode == 0 or message not in rejected.stderr.lower():
                    raise RuntimeError(f"launcher admitted invalid bus-clock tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("bus-clock rejection modified previous launcher output")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "memlmd-01g-bus-clock-storage-v1")]' not in ps1 or
                    '[string]$BusClockProfile' not in ps1 or
                    '"--bus-clock-profile", $BusClockProfile' not in ps1 or
                    '"--bus-clock-seed", $BusClockSeed' not in ps1 or
                    '"--bus-clock-evidence", $BusClockEvidence' not in ps1):
                raise RuntimeError("PowerShell launcher does not expose/forward -BusClockProfile")

        with tempfile.TemporaryDirectory(prefix="psprecomp-cache8-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--cache8-profile", CACHE8_PROFILE,
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            cache8_lines = [line for line in manifest if line.startswith("cache8_profile ")]
            expected_line = f'cache8_profile "{CACHE8_PROFILE}"'
            if cache8_lines != [expected_line]:
                raise RuntimeError(f"launcher emitted unexpected CACHE8 manifest line: {cache8_lines!r}")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence.get("cache8_profile") != CACHE8_PROFILE:
                raise RuntimeError(f"launcher lost CACHE8 profile identity: {evidence!r}")
            if evidence.get("cache8_raw_sha256") != CACHE8_RAW_SHA256:
                raise RuntimeError(f"launcher lost CACHE8 raw evidence digest: {evidence!r}")
            evidence_text = evidence.get("cache8_evidence", "")
            for required in ("HW-CACHE-008-20260907", "docs/CACHE8_RESULTS.md",
                             "aligned K0", "Config0x480", "non-K0 operand forms remain unsupported"):
                if required not in evidence_text:
                    raise RuntimeError("launcher CACHE8 evidence lost qualification boundary")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejection_cases = [
                (["--cache8-profile", "unmeasured"], "invalid choice"),
                (["--cache8-profile", ""], "invalid choice"),
            ]
            for extra, message in rejection_cases:
                rejected = run_boot_prepare(
                    "--output-dir", str(output_dir),
                    "--recipe", "reboot-producer",
                    "--module-input", "personalized",
                    "--kirk-latency-cycles", "7",
                    *extra,
                )
                if rejected.returncode == 0 or message not in rejected.stderr.lower():
                    raise RuntimeError(f"launcher admitted invalid CACHE8 profile tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("CACHE8 rejection modified previous launcher output")

            offset_output = Path(directory) / "boot-offsets"
            prepared = run_boot_prepare(
                "--output-dir", str(offset_output),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--cache8-profile", CACHE8_OFFSETS_PROFILE,
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (offset_output / "handoff.txt").read_text(encoding="utf-8").splitlines()
            cache8_lines = [line for line in manifest if line.startswith("cache8_profile ")]
            expected_line = f'cache8_profile "{CACHE8_OFFSETS_PROFILE}"'
            if cache8_lines != [expected_line]:
                raise RuntimeError(f"launcher emitted unexpected offset CACHE8 manifest line: {cache8_lines!r}")
            evidence = json.loads((offset_output / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence.get("cache8_profile") != CACHE8_OFFSETS_PROFILE:
                raise RuntimeError(f"launcher lost offset CACHE8 profile identity: {evidence!r}")
            if evidence.get("cache8_raw_sha256") != CACHE8_OFFSETS_RAW_SHA256:
                raise RuntimeError(f"launcher lost offset CACHE8 raw evidence digest: {evidence!r}")
            evidence_text = evidence.get("cache8_evidence", "")
            for required in ("HW-CACHE8-UNALIGNED-20260907", "docs/CACHE8_UNALIGNED_RESULTS.md",
                             "offsets0/0x28/0x3c", "other offsets", "non-K0 operands"):
                if required not in evidence_text:
                    raise RuntimeError("launcher offset CACHE8 evidence lost qualification boundary")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "psp-1000-hw-cache8-20260907", "psp-1000-hw-cache8-unaligned-20260907", "psp-1000-src-cache8-enabled-latch-20261029")]' not in ps1 or
                    '[string]$Cache8Profile' not in ps1 or
                    '"--cache8-profile", $Cache8Profile' not in ps1):
                raise RuntimeError("PowerShell launcher does not expose/forward -Cache8Profile")

        with tempfile.TemporaryDirectory(prefix="psprecomp-cache1a-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--cache1a-profile", CACHE1A_PROFILE,
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            cache1a_lines = [line for line in manifest if line.startswith("cache1a_profile ")]
            expected_line = f'cache1a_profile "{CACHE1A_PROFILE}"'
            if cache1a_lines != [expected_line]:
                raise RuntimeError(f"launcher emitted unexpected CACHE1A manifest line: {cache1a_lines!r}")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence.get("cache1a_profile") != CACHE1A_PROFILE:
                raise RuntimeError(f"launcher lost CACHE1A profile identity: {evidence!r}")
            if evidence.get("cache1a_raw_sha256") != CACHE1A_RAW_SHA256:
                raise RuntimeError(f"launcher lost CACHE1A raw evidence digest: {evidence!r}")
            if not evidence.get("cache1a_evidence", "").strip():
                raise RuntimeError("launcher CACHE1A evidence is empty")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejection_cases = [
                (["--cache1a-profile", "unmeasured"], "invalid choice"),
                (["--cache1a-profile", ""], "invalid choice"),
            ]
            for extra, message in rejection_cases:
                rejected = run_boot_prepare(
                    "--output-dir", str(output_dir),
                    "--recipe", "reboot-producer",
                    "--module-input", "personalized",
                    "--kirk-latency-cycles", "7",
                    *extra,
                )
                if rejected.returncode == 0 or message not in rejected.stderr.lower():
                    raise RuntimeError(f"launcher admitted invalid CACHE1A profile tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("CACHE1A rejection modified previous launcher output")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "psp-1000-hw-cache1a-20260907")]' not in ps1 or
                    '[string]$Cache1aProfile' not in ps1 or
                    '"--cache1a-profile", $Cache1aProfile' not in ps1):
                raise RuntimeError("PowerShell launcher does not expose/forward -Cache1aProfile")


        with tempfile.TemporaryDirectory(prefix="psprecomp-cache1b-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--cache1b-profile", CACHE1B_PROFILE,
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            cache1b_lines = [line for line in manifest if line.startswith("cache1b_profile ")]
            expected_line = f'cache1b_profile "{CACHE1B_PROFILE}"'
            if cache1b_lines != [expected_line]:
                raise RuntimeError(f"launcher emitted unexpected CACHE1B manifest line: {cache1b_lines!r}")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence.get("cache1b_profile") != CACHE1B_PROFILE:
                raise RuntimeError(f"launcher lost CACHE1B profile identity: {evidence!r}")
            if evidence.get("cache1b_raw_sha256") != CACHE1B_RAW_SHA256:
                raise RuntimeError(f"launcher lost CACHE1B raw evidence digest: {evidence!r}")
            evidence_text = evidence.get("cache1b_evidence", "")
            for required in ("HW-CACHE-01B-20260907", "docs/CACHE1B_RESULTS.md",
                             "Config0x480", "offsets 0/0x2c/0x3c",
                             "operand forms outside K0 Main RAM and the qualified "
                             "BootRom memlmd A00 scratch class remain unsupported"):
                if required not in evidence_text:
                    raise RuntimeError("launcher CACHE1B evidence lost qualification boundary")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejection_cases = [
                (["--cache1b-profile", "unmeasured"], "invalid choice"),
                (["--cache1b-profile", ""], "invalid choice"),
            ]
            for extra, message in rejection_cases:
                rejected = run_boot_prepare(
                    "--output-dir", str(output_dir),
                    "--recipe", "reboot-producer",
                    "--module-input", "personalized",
                    "--kirk-latency-cycles", "7",
                    *extra,
                )
                if rejected.returncode == 0 or message not in rejected.stderr.lower():
                    raise RuntimeError(f"launcher admitted invalid CACHE1B profile tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("CACHE1B rejection modified previous launcher output")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "psp-1000-hw-cache1b-20260907")]' not in ps1 or
                    '[string]$Cache1bProfile' not in ps1 or
                    '"--cache1b-profile", $Cache1bProfile' not in ps1):
                raise RuntimeError("PowerShell launcher does not expose/forward -Cache1bProfile")

        with tempfile.TemporaryDirectory(prefix="psprecomp-cache1b-bfc-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--cache1b-profile", CACHE1B_PROFILE,
                "--cache1b-bfc-profile", CACHE1B_BFC_PROFILE,
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            bfc_lines = [line for line in manifest if line.startswith("cache1b_bfc_profile ")]
            expected_line = f'cache1b_bfc_profile "{CACHE1B_BFC_PROFILE}"'
            if bfc_lines != [expected_line]:
                raise RuntimeError(f"launcher emitted unexpected CACHE1B BFC manifest line: {bfc_lines!r}")
            if [line for line in manifest if line.startswith("cache1b_profile ")] != [
                    f'cache1b_profile "{CACHE1B_PROFILE}"']:
                raise RuntimeError("launcher dropped the base CACHE1B manifest line")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence.get("cache1b_bfc_profile") != CACHE1B_BFC_PROFILE:
                raise RuntimeError(f"launcher lost CACHE1B BFC profile identity: {evidence!r}")
            if evidence.get("cache1b_bfc_raw_sha256") != CACHE1B_BFC_RAW_SHA256:
                raise RuntimeError(f"launcher lost CACHE1B BFC raw evidence digest: {evidence!r}")
            if evidence.get("cache1b_bfc_prx_sha256") != CACHE1B_BFC_PRX_SHA256:
                raise RuntimeError(f"launcher lost CACHE1B BFC probe PRX digest: {evidence!r}")
            evidence_text = evidence.get("cache1b_bfc_evidence", "")
            for required in ("HW-CACHE1B-BFC-001", CACHE1B_BFC_RAW_SHA256, CACHE1B_BFC_PRX_SHA256,
                             "containing-line set-index geometry inference",
                             "docs/hardware-results/HW-CACHE1B-ENABLED-LATCH-20260908.md",
                             "boot-data scratch byte knownness"):
                if required not in evidence_text:
                    raise RuntimeError("launcher CACHE1B BFC evidence lost qualification boundary")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejection_cases = [
                (["--cache1b-bfc-profile", "unmeasured"], "invalid choice"),
                (["--cache1b-bfc-profile", ""], "invalid choice"),
                (["--cache1b-bfc-profile", CACHE1B_BFC_PROFILE],
                 "--cache1b-bfc-profile requires --cache1b-profile"),
            ]
            for extra, message in rejection_cases:
                rejected = run_boot_prepare(
                    "--output-dir", str(output_dir),
                    "--recipe", "reboot-producer",
                    "--module-input", "personalized",
                    "--kirk-latency-cycles", "7",
                    *extra,
                )
                if rejected.returncode == 0 or message not in rejected.stderr.lower():
                    raise RuntimeError(f"launcher admitted invalid CACHE1B BFC tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("CACHE1B BFC rejection modified previous launcher output")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "psp-1000-hw-cache1b-bfc-miss-20260912")]' not in ps1 or
                    '[string]$Cache1bBfcProfile' not in ps1 or
                    '"--cache1b-bfc-profile", $Cache1bBfcProfile' not in ps1 or
                    'throw "Cache1bBfcProfile requires Cache1bProfile."' not in ps1):
                raise RuntimeError("PowerShell launcher does not expose/forward/guard -Cache1bBfcProfile")

        with tempfile.TemporaryDirectory(prefix="psprecomp-cache1b-memlmd-buffers-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--cache1b-profile", CACHE1B_PROFILE,
                "--cache1b-bfc-profile", CACHE1B_BFC_PROFILE,
                "--cache1b-memlmd-buffers-profile", CACHE1B_MEMLMD_BUFFERS_PROFILE,
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            if [line for line in manifest if line.startswith("cache1b_memlmd_buffers_profile ")] != [
                    f'cache1b_memlmd_buffers_profile "{CACHE1B_MEMLMD_BUFFERS_PROFILE}"']:
                raise RuntimeError("launcher emitted unexpected memlmd BFC buffer profile line")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence.get("cache1b_memlmd_buffers_profile") != CACHE1B_MEMLMD_BUFFERS_PROFILE:
                raise RuntimeError("launcher lost memlmd BFC buffer profile identity")
            evidence_text = evidence.get("cache1b_memlmd_buffers_evidence", "")
            if any(marker not in evidence_text for marker in CACHE1B_MEMLMD_BUFFERS_EVIDENCE_MARKERS):
                raise RuntimeError("launcher lost memlmd BFC buffer evidence boundary")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejection_cases = [
                (["--cache1b-memlmd-buffers-profile", "unmeasured"], "invalid choice"),
                (["--cache1b-memlmd-buffers-profile", CACHE1B_MEMLMD_BUFFERS_PROFILE],
                 "--cache1b-memlmd-buffers-profile requires --cache1b-profile"),
                (["--cache1b-profile", CACHE1B_PROFILE,
                  "--cache1b-memlmd-buffers-profile", CACHE1B_MEMLMD_BUFFERS_PROFILE],
                 "--cache1b-memlmd-buffers-profile requires --cache1b-bfc-profile"),
            ]
            for extra, message in rejection_cases:
                rejected = run_boot_prepare(
                    "--output-dir", str(output_dir),
                    "--recipe", "reboot-producer",
                    "--module-input", "personalized",
                    "--kirk-latency-cycles", "7",
                    *extra,
                )
                if rejected.returncode == 0 or message not in rejected.stderr.lower():
                    raise RuntimeError(
                        f"launcher admitted invalid memlmd BFC buffer tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("memlmd BFC buffer rejection modified previous launcher output")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "memlmd-01g-bfc-buffers-checked-miss-v1", "memlmd-01g-bfc-buffers-and-scratch-tail-checked-miss-v2")]' not in ps1 or
                    '[string]$Cache1bMemlmdBuffersProfile' not in ps1 or
                    '"--cache1b-memlmd-buffers-profile", $Cache1bMemlmdBuffersProfile' not in ps1 or
                    'throw "Cache1bMemlmdBuffersProfile requires Cache1bProfile."' not in ps1 or
                    'throw "Cache1bMemlmdBuffersProfile requires Cache1bBfcProfile."' not in ps1):
                raise RuntimeError("PowerShell launcher does not expose/forward/guard memlmd BFC buffer profile")

        with tempfile.TemporaryDirectory(prefix="psprecomp-kirk-async-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            common = [
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--ram-configuration-seed", "0x30000001",
                "--intc-init-profile", INTC_INIT_PROFILE,
            ]
            prepared = run_boot_prepare(*common, "--kirk-async-profile", KIRK_ASYNC_PROFILE)
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            async_lines = [line for line in manifest if line.startswith("kirk_async_profile ")]
            if async_lines != [f'kirk_async_profile "{KIRK_ASYNC_PROFILE}"']:
                raise RuntimeError(f"launcher emitted unexpected KIRK async manifest lines: {async_lines!r}")
            if [line for line in manifest if line.startswith("intc_init_profile ")] != [
                    f'intc_init_profile "{INTC_INIT_PROFILE}"']:
                raise RuntimeError("launcher dropped the required INTC init manifest line")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence.get("kirk_async_profile") != KIRK_ASYNC_PROFILE:
                raise RuntimeError(f"launcher lost KIRK async profile identity: {evidence!r}")
            if evidence.get("kirk_async_raw_sha256") != KIRK_ASYNC_RAW_SHA256:
                raise RuntimeError(f"launcher lost KIRK async raw evidence digest: {evidence!r}")
            if evidence.get("kirk_async_prx_sha256") != KIRK_ASYNC_PRX_SHA256:
                raise RuntimeError(f"launcher lost KIRK async probe PRX digest: {evidence!r}")
            evidence_text = evidence.get("kirk_async_evidence", "")
            for required in KIRK_ASYNC_EVIDENCE_MARKERS:
                if required not in evidence_text:
                    raise RuntimeError("launcher KIRK async evidence lost qualification boundary")
            # The runtime and the launcher must carry the same evidence literal.
            boot_main = (ROOT / "runtime/src/boot/boot_main.cpp").read_text(encoding="utf-8")
            marker = 'constexpr const char* kKirkAsyncEvidence = "'
            start = boot_main.index(marker) + len(marker)
            if boot_main[start:boot_main.index('";', start)] != evidence_text:
                raise RuntimeError("launcher and runtime KIRK async evidence literals diverged")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejection_cases = [
                (["--kirk-async-profile", "unmeasured"], "invalid choice"),
                (["--kirk-async-profile", ""], "invalid choice"),
                (["--kirk-async-profile", "psp-1000-src-kirk-async-20260912"], "invalid choice"),
                (["--recipe", "reboot-producer", "--module-input", "personalized",
                  "--kirk-latency-cycles", "7", "--ram-configuration-seed", "0x30000001",
                  "--kirk-async-profile", KIRK_ASYNC_PROFILE],
                 "--kirk-async-profile requires --intc-init-profile"),
            ]
            for extra, message in rejection_cases:
                rejected = run_boot_prepare("--output-dir", str(output_dir), *extra)
                if rejected.returncode == 0 or message not in rejected.stderr.lower():
                    raise RuntimeError(f"launcher admitted invalid KIRK async tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("KIRK async rejection modified previous launcher output")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "psp-1000-hw-kirk-async-irq-20260912")]' not in ps1 or
                    '[string]$KirkAsyncProfile' not in ps1 or
                    '"--kirk-async-profile", $KirkAsyncProfile' not in ps1 or
                    'throw "KirkAsyncProfile requires IntcInitProfile."' not in ps1):
                raise RuntimeError("PowerShell launcher does not expose/forward/guard -KirkAsyncProfile")

        with tempfile.TemporaryDirectory(prefix="psprecomp-kirk-cmd17-null-destination-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            common = [
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--ram-configuration-seed", "0x30000001",
                "--intc-init-profile", INTC_INIT_PROFILE,
                "--kirk-async-profile", KIRK_ASYNC_PROFILE,
            ]
            prepared = run_boot_prepare(
                *common, "--kirk-cmd17-null-destination-profile",
                KIRK_CMD17_NULL_DESTINATION_PROFILE)
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            if [line for line in manifest if line.startswith("kirk_cmd17_null_destination_profile ")] != [
                    f'kirk_cmd17_null_destination_profile "{KIRK_CMD17_NULL_DESTINATION_PROFILE}"']:
                raise RuntimeError("launcher emitted unexpected command17 null-destination manifest line")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence.get("kirk_cmd17_null_destination_profile") != KIRK_CMD17_NULL_DESTINATION_PROFILE:
                raise RuntimeError("launcher lost command17 null-destination profile identity")
            evidence_text = evidence.get("kirk_cmd17_null_destination_evidence", "")
            for required in KIRK_CMD17_NULL_DESTINATION_EVIDENCE_MARKERS:
                if required not in evidence_text:
                    raise RuntimeError("launcher command17 evidence lost qualification boundary")
            boot_main = (ROOT / "runtime/src/boot/boot_main.cpp").read_text(encoding="utf-8")
            if (KIRK_CMD17_NULL_DESTINATION_PROFILE not in boot_main or
                    "KirkCommand17NullDestinationProfile" not in boot_main or
                    "config.command17_null_destination_profile" not in boot_main):
                raise RuntimeError("runtime does not wire command17 null-destination profile")
            for marker in KIRK_CMD17_NULL_DESTINATION_EVIDENCE_MARKERS:
                if marker not in boot_main:
                    raise RuntimeError("runtime command17 evidence literal lost qualification boundary")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejection_cases = [
                (["--kirk-cmd17-null-destination-profile", "unmeasured"], "invalid choice"),
                (["--kirk-cmd17-null-destination-profile",
                  "psp-1000-src-kirk-cmd17-null-destination-20260922"], "invalid choice"),
                (["--kirk-cmd17-null-destination-profile", KIRK_CMD17_NULL_DESTINATION_PROFILE,
                  "--kirk-async-profile", ""], "invalid choice"),
                (["--kirk-cmd17-null-destination-profile", KIRK_CMD17_NULL_DESTINATION_PROFILE,
                  "--intc-init-profile", ""], "invalid choice"),
                (["--kirk-cmd17-null-destination-profile", KIRK_CMD17_NULL_DESTINATION_PROFILE,
                  "--kirk-async-profile", KIRK_ASYNC_PROFILE],
                 "--kirk-async-profile requires --intc-init-profile"),
                (["--kirk-cmd17-null-destination-profile", KIRK_CMD17_NULL_DESTINATION_PROFILE,
                  "--kirk-async-profile", KIRK_ASYNC_PROFILE,
                  "--intc-init-profile", INTC_INIT_PROFILE],
                 "requires --kirk-latency-cycles"),
            ]
            for extra, message in rejection_cases:
                rejected = run_boot_prepare(
                    "--output-dir", str(output_dir),
                    "--recipe", "reboot-producer", "--module-input", "personalized",
                    *extra)
                if rejected.returncode == 0 or message not in rejected.stderr.lower():
                    raise RuntimeError(
                        f"launcher admitted invalid command17 null-destination tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("command17 null-destination rejection modified previous launcher output")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "psp-1000-hw-kirk-cmd17-null-destination-20260922")]' not in ps1 or
                    '[string]$KirkCmd17NullDestinationProfile' not in ps1 or
                    '"--kirk-cmd17-null-destination-profile", $KirkCmd17NullDestinationProfile' not in ps1 or
                    'throw "KirkCmd17NullDestinationProfile requires KirkAsyncProfile."' not in ps1 or
                    'throw "KirkCmd17NullDestinationProfile requires IntcInitProfile."' not in ps1):
                raise RuntimeError(
                    "PowerShell launcher does not expose/forward/guard -KirkCmd17NullDestinationProfile")

        with tempfile.TemporaryDirectory(prefix="psprecomp-mtic-status-ie-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            common = [
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--ram-configuration-seed", "0x30000001",
            ]
            prepared = run_boot_prepare(*common, "--mtic-status-ie-profile", MTIC_STATUS_IE_PROFILE)
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            latch_lines = [line for line in manifest if line.startswith("mtic_status_ie_profile ")]
            if latch_lines != [f'mtic_status_ie_profile "{MTIC_STATUS_IE_PROFILE}"']:
                raise RuntimeError(f"launcher emitted unexpected MTIC/Status.IE manifest lines: {latch_lines!r}")
            # The runtime refuses a latch seed that disagrees with Status bit 0,
            # so the launcher's own seed pair must already agree.
            status_lines = [line for line in manifest if line.startswith("status ")]
            latch_seed_lines = [line for line in manifest if line.startswith("interrupt_control ")]
            if len(status_lines) != 1 or len(latch_seed_lines) != 1:
                raise RuntimeError("launcher manifest lacks a single status/interrupt_control seed pair")
            status_seed = int(status_lines[0].split()[1], 16)
            latch_seed = int(latch_seed_lines[0].split()[1], 0)
            if (status_seed & 1) != latch_seed:
                raise RuntimeError("launcher seeds Status bit 0 and the interrupt latch differently")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence.get("mtic_status_ie_profile") != MTIC_STATUS_IE_PROFILE:
                raise RuntimeError(f"launcher lost MTIC/Status.IE profile identity: {evidence!r}")
            if evidence.get("mtic_status_ie_raw_sha256") != MTIC_STATUS_IE_RAW_SHA256:
                raise RuntimeError(f"launcher lost MTIC/Status.IE raw evidence digest: {evidence!r}")
            if evidence.get("mtic_status_ie_prx_sha256") != MTIC_STATUS_IE_PRX_SHA256:
                raise RuntimeError(f"launcher lost MTIC/Status.IE probe PRX digest: {evidence!r}")
            evidence_text = evidence.get("mtic_status_ie_evidence", "")
            for marker in MTIC_STATUS_IE_EVIDENCE_MARKERS:
                if marker not in evidence_text:
                    raise RuntimeError(f"launcher MTIC/Status.IE evidence lacks {marker!r}")
            boot_main = (ROOT / "runtime/src/boot/boot_main.cpp").read_text(encoding="utf-8")
            marker = 'constexpr const char* kMticStatusIeEvidence = "'
            start = boot_main.index(marker) + len(marker)
            if boot_main[start:boot_main.index('";', start)] != evidence_text:
                raise RuntimeError("launcher and runtime MTIC/Status.IE evidence literals diverged")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            for extra, message in [
                (["--mtic-status-ie-profile", "unmeasured"], "invalid choice"),
                (["--mtic-status-ie-profile", ""], "invalid choice"),
                (["--mtic-status-ie-profile", "psp-1000-src-mtic-status-ie-20260912"], "invalid choice"),
            ]:
                rejected = run_boot_prepare("--output-dir", str(output_dir), *extra)
                if rejected.returncode == 0 or message not in rejected.stderr.lower():
                    raise RuntimeError(f"launcher admitted invalid MTIC/Status.IE tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("MTIC/Status.IE rejection modified previous launcher output")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "psp-1000-hw-mtic-status-ie-20260912")]' not in ps1 or
                    '[string]$MticStatusIeProfile' not in ps1 or
                    '"--mtic-status-ie-profile", $MticStatusIeProfile' not in ps1):
                raise RuntimeError("PowerShell launcher does not expose/forward -MticStatusIeProfile")

        with tempfile.TemporaryDirectory(prefix="psprecomp-exception-control-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--exception-control-profile", EXCEPTION_CONTROL_PROFILE,
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            exception_lines = [line for line in manifest if line.startswith("exception_control ")]
            expected_line = f'exception_control "{EXCEPTION_CONTROL_PROFILE}"'
            if exception_lines != [expected_line]:
                raise RuntimeError(f"launcher emitted unexpected Exception control manifest line: {exception_lines!r}")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if (evidence["exception_control_profile"], evidence["exception_control_evidence"]) != (
                    EXCEPTION_CONTROL_PROFILE, EXCEPTION_CONTROL_EVIDENCE):
                raise RuntimeError(f"launcher lost Exception control evidence: {evidence!r}")
            for required in (
                    "0565eb11300b53f2c75c92bb5dc76f5e9a398605bcacd5652ca779ca530adf83",
                    "uOFW source ownership", "control 25 zero", "control 9 NMI handler",
                    "control 18 NMI table", "data 25 exception entry",
                    "validity remains false until the guest writes",
                    "compiled dispatch is disabled", "other COP0 controls",
                    "CXC9=0x880214f8", "CXC18=0x88022c48",
                    "CXC25=0x00000000", "MXC25=0x88021440",
                    "a23c5679de1976b41586f02308329389c2ec913bea5bc511bc4dbcdeeb0d340c",
                    "not reset or write-hazard measurement", "no NMI behavior claim"):
                if required not in evidence["exception_control_evidence"]:
                    raise RuntimeError("launcher Exception control evidence lost qualification boundary")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejected = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--kirk-latency-cycles", "7",
                "--exception-control-profile", "unmeasured",
            )
            if rejected.returncode == 0 or "invalid choice" not in rejected.stderr:
                raise RuntimeError("launcher admitted unknown Exception control profile")
            if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                    (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                raise RuntimeError("Exception control rejection modified previous launcher output")

        with tempfile.TemporaryDirectory(prefix="psprecomp-interrupt-control-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--interrupt-control-profile", INTERRUPT_CONTROL_PROFILE,
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            interrupt_lines = [line for line in manifest if line.startswith("interrupt_control_profile ")]
            expected_line = f'interrupt_control_profile "{INTERRUPT_CONTROL_PROFILE}"'
            if interrupt_lines != [expected_line]:
                raise RuntimeError(f"launcher emitted unexpected Interrupt control manifest line: {interrupt_lines!r}")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if (evidence["interrupt_control_profile"], evidence["interrupt_control_profile_evidence"]) != (
                    INTERRUPT_CONTROL_PROFILE, INTERRUPT_CONTROL_EVIDENCE):
                raise RuntimeError(f"launcher lost Interrupt control evidence: {evidence!r}")
            for required in (
                    "0b715829dc182a473375be2f8fe2a0e1120aaf037a1b13fcf653aa18d9ff2c5f",
                    "docs/INTERRUPT_CONTROL_RESULTS.md", "control14 SP_KERNEL",
                    "control15 zero", "disabled interrupt-control latch", "no pending exception or EXL/ERL",
                    "not reset state", "no write-hazard", "write-mask", "readback",
                    "interrupt delivery"):
                if required not in evidence["interrupt_control_profile_evidence"]:
                    raise RuntimeError("launcher Interrupt control evidence lost qualification boundary")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejection_cases = [
                (["--interrupt-control-profile", "unmeasured"], "invalid choice"),
                (["--interrupt-control-profile", ""], "invalid choice"),
            ]
            for extra, message in rejection_cases:
                rejected = run_boot_prepare(
                    "--output-dir", str(output_dir),
                    "--recipe", "reboot-producer",
                    "--module-input", "personalized",
                    "--kirk-latency-cycles", "7",
                    *extra,
                )
                if rejected.returncode == 0 or message not in rejected.stderr.lower():
                    raise RuntimeError(f"launcher admitted invalid Interrupt control tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("Interrupt control rejection modified previous launcher output")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "interruptman-main-cop0-init-v1")]' not in ps1 or
                    '[string]$InterruptControlProfile' not in ps1 or
                    '"--interrupt-control-profile", $InterruptControlProfile' not in ps1):
                raise RuntimeError("PowerShell launcher does not expose/forward -InterruptControlProfile")



        with tempfile.TemporaryDirectory(prefix="psprecomp-status-im-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--interrupt-control", "0",
                "--status-im-profile", STATUS_IM_PROFILE,
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            status_lines = [line for line in manifest if line.startswith("status_im_profile ")]
            expected_line = f'status_im_profile "{STATUS_IM_PROFILE}"'
            if status_lines != [expected_line]:
                raise RuntimeError(f"launcher emitted unexpected Status IM manifest line: {status_lines!r}")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence.get("status_im_profile") != STATUS_IM_PROFILE:
                raise RuntimeError(f"launcher lost Status IM profile identity: {evidence!r}")
            for required in STATUS_IM_EVIDENCE_MARKERS:
                if required not in evidence.get("status_im_profile_evidence", ""):
                    raise RuntimeError("launcher Status IM evidence lost qualification boundary")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejection_cases = [
                (["--status-im-profile", "unmeasured", "--interrupt-control", "0"], "invalid choice"),
                (["--status-im-profile", "", "--interrupt-control", "0"], "invalid choice"),
                (["--status-im-profile", STATUS_IM_PROFILE, "--interrupt-control", "1"],
                 "requires --interrupt-control 0"),
            ]
            for extra, message in rejection_cases:
                rejected = run_boot_prepare(
                    "--output-dir", str(output_dir),
                    "--recipe", "reboot-producer",
                    "--module-input", "personalized",
                    "--kirk-latency-cycles", "7",
                    *extra,
                )
                if rejected.returncode == 0 or message not in rejected.stderr.lower():
                    raise RuntimeError(f"launcher admitted invalid Status IM tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("Status IM rejection modified previous launcher output")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "interruptman-main-cp0-status-im-v1")]' not in ps1 or
                    '[string]$StatusImProfile' not in ps1 or
                    '"--status-im-profile", $StatusImProfile' not in ps1):
                raise RuntimeError("PowerShell launcher does not expose/forward -StatusImProfile")

        with tempfile.TemporaryDirectory(prefix="psprecomp-interrupt-dispatch-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            common = [
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--ram-configuration-seed", "0x30000001",
                "--exception-control-profile", EXCEPTION_CONTROL_PROFILE,
                "--interrupt-control-profile", INTERRUPT_CONTROL_PROFILE,
                "--intc-init-profile", INTC_INIT_PROFILE,
                "--mtic-status-ie-profile", MTIC_STATUS_IE_PROFILE,
                "--interrupt-dispatch-profile", INTERRUPT_DISPATCH_PROFILE,
            ]
            seed_evidence = (
                "explicit exploratory COP0 control 23 seed: no syscall ran before the first interrupt; "
                "not a measured reset value")
            prepared = run_boot_prepare(*common, "--cp0-control23-seed", "0x0",
                                         "--cp0-control23-seed-evidence", seed_evidence)
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            if [line for line in manifest if line.startswith("interrupt_dispatch_profile ")] != [
                    f' interrupt_dispatch_profile "{INTERRUPT_DISPATCH_PROFILE}"'.lstrip()]:
                raise RuntimeError("launcher emitted unexpected interrupt dispatch profile line")
            if [line for line in manifest if line.startswith("cp0_control23 ")] != [
                    f'cp0_control23 0x00000000 "{seed_evidence}"']:
                raise RuntimeError("launcher emitted unexpected control 23 seed line")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence.get("interrupt_dispatch_profile") != INTERRUPT_DISPATCH_PROFILE:
                raise RuntimeError("launcher lost interrupt dispatch profile identity")
            if "no hardware capture of delivery exists" not in evidence.get("interrupt_dispatch_evidence", ""):
                raise RuntimeError("launcher lost interrupt dispatch evidence boundary")
            if (evidence.get("cp0_control23_seed"), evidence.get("cp0_control23_evidence")) != (
                    "0x00000000", seed_evidence):
                raise RuntimeError("launcher lost control 23 seed evidence")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejection_cases = [
                (["--interrupt-dispatch-profile", "unmeasured"], "invalid choice"),
                (["--interrupt-dispatch-profile", INTERRUPT_DISPATCH_PROFILE,
                  "--exception-control-profile", EXCEPTION_CONTROL_PROFILE,
                  "--interrupt-control-profile", INTERRUPT_CONTROL_PROFILE,
                  "--mtic-status-ie-profile", MTIC_STATUS_IE_PROFILE],
                 "requires --intc-init-profile"),
                (["--interrupt-dispatch-profile", INTERRUPT_DISPATCH_PROFILE,
                  "--intc-init-profile", INTC_INIT_PROFILE,
                  "--interrupt-control-profile", INTERRUPT_CONTROL_PROFILE,
                  "--mtic-status-ie-profile", MTIC_STATUS_IE_PROFILE],
                 "requires --exception-control-profile"),
                (["--interrupt-dispatch-profile", INTERRUPT_DISPATCH_PROFILE,
                  "--intc-init-profile", INTC_INIT_PROFILE,
                  "--exception-control-profile", EXCEPTION_CONTROL_PROFILE,
                  "--mtic-status-ie-profile", MTIC_STATUS_IE_PROFILE],
                 "requires --interrupt-control-profile"),
                (["--interrupt-dispatch-profile", INTERRUPT_DISPATCH_PROFILE,
                  "--intc-init-profile", INTC_INIT_PROFILE,
                  "--exception-control-profile", EXCEPTION_CONTROL_PROFILE,
                  "--interrupt-control-profile", INTERRUPT_CONTROL_PROFILE],
                 "requires --mtic-status-ie-profile"),
                (["--cp0-control23-seed", "0x0"], "require --interrupt-dispatch-profile"),
                (["--interrupt-dispatch-profile", INTERRUPT_DISPATCH_PROFILE,
                  "--cp0-control23-seed", "0x0"], "must be supplied together"),
                (["--interrupt-dispatch-profile", INTERRUPT_DISPATCH_PROFILE,
                  "--cp0-control23-seed-evidence", seed_evidence], "must be supplied together"),
                (["--interrupt-dispatch-profile", INTERRUPT_DISPATCH_PROFILE,
                  "--cp0-control23-seed", "0x0", "--cp0-control23-seed-evidence", ""],
                 "must be nonempty"),
            ]
            for extra, message in rejection_cases:
                rejected = run_boot_prepare(*common[:12], *extra)
                if rejected.returncode == 0 or message not in rejected.stderr.lower():
                    raise RuntimeError(f"launcher admitted invalid interrupt dispatch tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("interrupt dispatch rejection modified previous launcher output")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "interruptman-01g-interrupt-dispatch-v1")]' not in ps1 or
                    '[string]$InterruptDispatchProfile' not in ps1 or
                    '"--interrupt-dispatch-profile", $InterruptDispatchProfile' not in ps1 or
                    '[string]$Cp0Control23Seed' not in ps1 or
                    '[string]$Cp0Control23SeedEvidence' not in ps1 or
                    '"--cp0-control23-seed", $Cp0Control23Seed' not in ps1 or
                    '"--cp0-control23-seed-evidence", $Cp0Control23SeedEvidence' not in ps1):
                raise RuntimeError("PowerShell launcher does not expose/forward Group B dispatch flags")


        with tempfile.TemporaryDirectory(prefix="psprecomp-count-clock-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            seed_evidence = "synthetic launcher test seed; not hardware boot or reset state"
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--count-clock-profile", COUNT_CLOCK_PROFILE,
                "--count-seed", "0",
                "--count-seed-evidence", seed_evidence,
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            count_lines = [line for line in manifest if line.startswith("count_clock ")]
            expected_line = f'count_clock "{COUNT_CLOCK_PROFILE}" 0x00000000 "{seed_evidence}"'
            if count_lines != [expected_line]:
                raise RuntimeError(f"launcher emitted unexpected Count clock manifest line: {count_lines!r}")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if (evidence["count_clock_profile"], evidence["count_seed"],
                    evidence["count_seed_evidence"], evidence["count_clock_input_epoch"],
                    evidence["count_clock_raw_sha256"]) != (
                    COUNT_CLOCK_PROFILE, "0x00000000", seed_evidence, 0, COUNT_CLOCK_RAW_SHA256):
                raise RuntimeError(f"launcher lost Count clock identity: {evidence!r}")
            if evidence["count_clock_rate"] != {
                    "ticks_per_active_cycle_numerator": 1,
                    "ticks_per_active_cycle_denominator": 1}:
                raise RuntimeError("launcher lost Count clock active-cycle rate")
            if evidence["count_clock_frequency_observation"] != {"cpu_mhz": 222, "bus_mhz": 111}:
                raise RuntimeError("launcher lost Count clock frequency observation")
            for required in ("backward taken BNE cost 3", "uncalibrated", "elapsed idle/device time is not charged"):
                if required not in evidence["count_clock_evidence"]:
                    raise RuntimeError("launcher Count evidence lost functional timing boundary")
            before = (output_dir / "handoff.txt").read_bytes()
            rejection_cases = [
                (["--count-clock-profile", COUNT_CLOCK_PROFILE, "--count-seed", "0"],
                 "must be supplied together"),
                (["--count-clock-profile", COUNT_CLOCK_PROFILE, "--count-seed-evidence", seed_evidence],
                 "must be supplied together"),
                (["--count-seed", "0", "--count-seed-evidence", seed_evidence],
                 "must be supplied together"),
                (["--count-clock-profile", COUNT_CLOCK_PROFILE, "--count-seed", "0", "--count-seed-evidence", ""],
                 "Count seed evidence must be nonempty"),
                (["--count-clock-profile", COUNT_CLOCK_PROFILE, "--count-seed", "0x100000000", "--count-seed-evidence", seed_evidence],
                 "count-seed must be a 32-bit value"),
                (["--count-clock-profile", "unmeasured", "--count-seed", "0", "--count-seed-evidence", seed_evidence],
                 "invalid choice"),
            ]
            for extra, message in rejection_cases:
                failed = run_boot_prepare(
                    "--output-dir", str(output_dir),
                    "--recipe", "reboot-producer",
                    "--module-input", "personalized",
                    "--kirk-latency-cycles", "7",
                    *extra,
                )
                if failed.returncode == 0 or message not in failed.stderr:
                    raise RuntimeError(f"launcher admitted invalid Count clock tuple {extra!r}: {failed.stderr}")
                if (output_dir / "handoff.txt").read_bytes() != before:
                    raise RuntimeError("Count clock rejection modified previous launcher output")


        with tempfile.TemporaryDirectory(prefix="psprecomp-count-compare-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            seed_evidence = "synthetic Count/Compare launcher seed; not reset state"
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--count-clock-profile", COUNT_CLOCK_PROFILE,
                "--count-seed", "0x4b1e58f0",
                "--count-seed-evidence", seed_evidence,
                "--count-compare-profile", COUNT_COMPARE_PROFILE,
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            expected_count = f'count_clock "{COUNT_CLOCK_PROFILE}" 0x4b1e58f0 "{seed_evidence}"'
            expected_compare = f'count_compare_profile "{COUNT_COMPARE_PROFILE}"'
            if [line for line in manifest if line.startswith("count_clock ")] != [expected_count]:
                raise RuntimeError("launcher emitted unexpected Count clock line with Count/Compare profile")
            if [line for line in manifest if line.startswith("count_compare_profile ")] != [expected_compare]:
                raise RuntimeError("launcher emitted unexpected Count/Compare manifest line")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence.get("count_compare_profile") != COUNT_COMPARE_PROFILE:
                raise RuntimeError(f"launcher lost Count/Compare profile identity: {evidence!r}")
            for marker in COUNT_COMPARE_EVIDENCE_MARKERS:
                if marker not in evidence.get("count_compare_evidence", ""):
                    raise RuntimeError("launcher Count/Compare evidence lost qualification boundary")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejection_cases = [
                (["--count-compare-profile", "unmeasured"], "invalid choice"),
                (["--count-compare-profile", ""], "invalid choice"),
                (["--count-compare-profile", COUNT_COMPARE_PROFILE],
                 "requires --count-clock-profile"),
            ]
            for extra, message in rejection_cases:
                rejected = run_boot_prepare(
                    "--output-dir", str(output_dir),
                    "--recipe", "reboot-producer",
                    "--module-input", "personalized",
                    "--kirk-latency-cycles", "7",
                    *extra,
                )
                if rejected.returncode == 0 or message.lower() not in rejected.stderr.lower():
                    raise RuntimeError(f"launcher admitted invalid Count/Compare tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("Count/Compare rejection modified previous launcher output")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "interruptman-main-count-compare-functional-v1")]' not in ps1 or
                    '[string]$CountCompareProfile' not in ps1 or
                    '"--count-compare-profile", $CountCompareProfile' not in ps1):
                raise RuntimeError("PowerShell launcher does not expose/forward -CountCompareProfile")

        with tempfile.TemporaryDirectory(prefix="psprecomp-intc-init-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            common = [
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--ram-configuration-seed", "0x30000001",
            ]
            prepared = run_boot_prepare(*common, "--intc-init-profile", INTC_INIT_PROFILE)
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            intc_lines = [line for line in manifest if line.startswith("intc_init_profile ")]
            expected_line = f'intc_init_profile "{INTC_INIT_PROFILE}"'
            if intc_lines != [expected_line]:
                raise RuntimeError(f"launcher emitted unexpected INTC init manifest line: {intc_lines!r}")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence.get("intc_init_profile") != INTC_INIT_PROFILE:
                raise RuntimeError(f"launcher lost INTC init profile identity: {evidence!r}")
            for marker in INTC_INIT_EVIDENCE_MARKERS:
                if marker not in evidence.get("intc_init_evidence", ""):
                    raise RuntimeError("launcher INTC init evidence lost qualification boundary")
            before_manifest = (output_dir / "handoff.txt").read_bytes()
            before_evidence = (output_dir / "handoff-evidence.json").read_bytes()
            rejection_cases = [
                (["--intc-init-profile", "unmeasured"], "invalid choice"),
                (["--intc-init-profile", ""], "invalid choice"),
                (["--recipe", "reboot-producer", "--module-input", "personalized",
                  "--kirk-latency-cycles", "7", "--intc-init-profile", INTC_INIT_PROFILE],
                 "requires personalized reboot-producer and --ram-configuration-seed"),
                (["--recipe", "reboot-producer", "--module-input", "encrypted",
                  "--ram-configuration-seed", "0x30000001", "--intc-init-profile", INTC_INIT_PROFILE],
                 "requires personalized reboot-producer"),
                (["--recipe", "reboot-prefix", "--module-input", "encrypted",
                  "--ram-configuration-seed", "0x30000001", "--intc-init-profile", INTC_INIT_PROFILE],
                 "requires personalized reboot-producer"),
            ]
            for extra, message in rejection_cases:
                rejected = run_boot_prepare("--output-dir", str(output_dir), *extra)
                if rejected.returncode == 0 or message not in rejected.stderr:
                    raise RuntimeError(f"launcher admitted invalid INTC init tuple {extra!r}: {rejected.stderr}")
                if ((output_dir / "handoff.txt").read_bytes() != before_manifest or
                        (output_dir / "handoff-evidence.json").read_bytes() != before_evidence):
                    raise RuntimeError("INTC init rejection modified previous launcher output")

            ps1 = (ROOT / "tools/boot/run_boot.ps1").read_text(encoding="utf-8")
            if ('[ValidateSet("", "interruptman-01g-intc-init-v1")]' not in ps1 or
                    '[string]$IntcInitProfile' not in ps1 or
                    '"--intc-init-profile", $IntcInitProfile' not in ps1):
                raise RuntimeError("PowerShell launcher does not expose/forward -IntcInitProfile")

        with tempfile.TemporaryDirectory(prefix="psprecomp-memory-protection-launcher-") as directory:
            output_dir = Path(directory) / "boot"
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--cp0-register24-seed", "0xec400000",
                "--kirk-latency-cycles", "7",
                "--ram-configuration-seed", "0x30000001",
                "--memory-protection-profile", MEMORY_PROTECTION_PROFILE,
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            protection_lines = [line for line in manifest if line.startswith("memory_protection_profile ")]
            if len(protection_lines) != 1 or MEMORY_PROTECTION_PROFILE not in protection_lines[0]:
                raise RuntimeError(f"launcher did not emit memory protection profile: {protection_lines!r}")
            required_evidence = (
                STAGE3_NANDIPL_SHA256, "0xBC000000/4/8/C",
                "0x27C8/0x27D8/0x27E8/0x27F8", "previous-stage transfer not proven",
                "not reset/live table")
            if not all(text in protection_lines[0] for text in required_evidence):
                raise RuntimeError(f"memory protection manifest evidence is incomplete: {protection_lines[0]!r}")
            ram_lines = [line for line in manifest if line.startswith("ram_configuration ")]
            if len(ram_lines) != 1 or manifest.index(ram_lines[0]) > manifest.index(protection_lines[0]):
                raise RuntimeError("memory protection profile must follow an explicit RAM configuration seed")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence["memory_protection_profile"] != MEMORY_PROTECTION_PROFILE:
                raise RuntimeError("memory protection profile evidence identity changed")
            if evidence["memory_protection_stage3"]["sha256"] != STAGE3_NANDIPL_SHA256:
                raise RuntimeError("stage3 protection seed evidence lost SHA binding")
            if evidence["memory_protection_stage3"]["store_values"] != ["0xcccccccc"] * 4:
                raise RuntimeError("stage3 protection seed evidence lost C-table binding")
            if STAGE3_NANDIPL.is_file() and not evidence["memory_protection_stage3"].get("available"):
                raise RuntimeError("launcher did not validate the available stage3 artifact")
            if STAGE3_NANDIPL.is_file() and hashlib.sha256(STAGE3_NANDIPL.read_bytes()).hexdigest() != STAGE3_NANDIPL_SHA256:
                raise RuntimeError("test fixture stage3 NAND IPL identity changed")

            missing_ram = run_boot_prepare(
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--kirk-latency-cycles", "7",
                "--memory-protection-profile", MEMORY_PROTECTION_PROFILE,
            )
            if missing_ram.returncode == 0 or "requires --ram-configuration-seed" not in missing_ram.stderr:
                raise RuntimeError("memory protection profile admitted without RAM configuration")
            bad_profile = run_boot_prepare(
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--kirk-latency-cycles", "7",
                "--ram-configuration-seed", "0x30000001",
                "--memory-protection-profile", "unmeasured",
            )
            if bad_profile.returncode == 0:
                raise RuntimeError("launcher admitted unknown memory protection profile")

            startup_profile = "sysmem-01g-no-extended-partitions-v1"
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir), "--recipe", "reboot-producer",
                "--module-input", "personalized", "--kirk-latency-cycles", "7",
                "--ram-configuration-seed", "0x30000001",
                "--memory-protection-profile", MEMORY_PROTECTION_PROFILE,
                "--memory-startup-profile", startup_profile)
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_bytes())
            if evidence["memory_startup_profile"] != startup_profile:
                raise RuntimeError("startup profile identity missing")
            for required in ("initial48 unknown", "seed01ff009f", "not reset state",
                             "80a851f3f1f41abbc8b85b4ca07832e93e9b15884e99fc1478fe1acc42306d53"):
                if required not in evidence["memory_startup_evidence"] or required not in manifest:
                    raise RuntimeError("startup evidence lost explicit seed/uncertainty binding")
            rejected = run_boot_prepare("--memory-startup-profile", startup_profile)
            if rejected.returncode == 0 or "requires --memory-protection-profile" not in rejected.stderr:
                raise RuntimeError("startup profile admitted without protection profile")

        with tempfile.TemporaryDirectory(prefix="psprecomp-static-profile-launcher-") as directory:
            root = Path(directory)
            key_path = root / "keys.bin"
            key_bytes = bytes(range(32))
            key_path.write_bytes(key_bytes)
            output = root / "output"
            common = ["--recipe", "reboot-producer", "--module-input", "personalized",
                      "--kirk-latency-cycles", "7", "--output-dir", str(output),
                      "--kirk-static-profile", "synthetic-test-profile",
                      "--kirk-static-evidence", "synthetic test input"]
            prepared = run_boot_prepare(*common, "--kirk-static-keys", str(key_path))
            if prepared.returncode:
                raise RuntimeError(prepared.stderr)
            evidence = json.loads((output / "handoff-evidence.json").read_bytes())
            static = evidence["kirk_static_runtime"]
            digest = hashlib.sha256(key_bytes).hexdigest()
            if (static["sha256"] != digest or static["command7_latency_cycles"] != 7 or
                    static["command1_latency_cycles"] != 7):
                raise RuntimeError("launcher lost explicit static KIRK key/timing identity")
            lines = (output / "handoff.txt").read_text(encoding="utf8").splitlines()
            if len([line for line in lines if line.startswith(f"kirk_static_runtime 7 7 32 {digest} ")]) != 1:
                raise RuntimeError("launcher omitted static KIRK profile declaration")
            key_path.write_bytes(key_bytes[:-1])
            before = (output / "handoff.txt").read_bytes()
            failed = run_boot_prepare(*common, "--kirk-static-keys", str(key_path))
            if failed.returncode == 0 or (output / "handoff.txt").read_bytes() != before:
                raise RuntimeError("short KIRK key bundle admitted or modified previous output")
            alias = output / "run-identity.json"
            alias.write_bytes(key_bytes)
            failed = run_boot_prepare(*common, "--kirk-static-keys", str(alias))
            if failed.returncode == 0 or alias.read_bytes() != key_bytes:
                raise RuntimeError("launcher overwrote aliased KIRK key input")
            key_path.write_bytes(key_bytes)
            for extra in (["--recipe", "reboot-prefix"], ["--module-input", "encrypted"],
                          ["--kirk-static-evidence", ""]):
                failed = run_boot_prepare(*common, "--kirk-static-keys", str(key_path), *extra)
                if failed.returncode == 0:
                    raise RuntimeError("launcher admitted incomplete/unused static KIRK profile")

        boot_window = bytearray(0x400)
        boot_window[0x200:0x204] = (0x44371601).to_bytes(4, "little")
        boot_window_bytes = bytes(boot_window)
        boot_window_sha = hashlib.sha256(boot_window_bytes).hexdigest()
        boot_window_profile = "synthetic-postipl-window-profile-v1"
        boot_window_evidence = "synthetic public prepare-only boot data window test"
        scratch_profile = "memlmd-01g-a00-guest-written-scratch-v1"
        with tempfile.TemporaryDirectory(prefix="psprecomp-boot-layout-bootdata-runboot-") as directory:
            root = Path(directory)
            window_path = root / "bootdata.bin"
            output_dir = root / "boot"
            window_path.write_bytes(boot_window_bytes)
            prepared = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--config-seed", "0x480",
                "--kirk-latency-cycles", "7",
                "--boot-data-window", str(window_path),
                "--boot-data-profile", boot_window_profile,
                "--boot-data-evidence", boot_window_evidence,
                "--boot-data-scratch-profile", scratch_profile,
                "--boot-data-scratch-evidence", "uOFW A00 scratch source extent; no seed bytes",
            )
            if prepared.returncode != 0:
                raise RuntimeError(prepared.stderr)
            manifest = (output_dir / "handoff.txt").read_text(encoding="utf-8").splitlines()
            boot_data_lines = [line for line in manifest if line.startswith("boot_data_window ")]
            if len(boot_data_lines) != 1:
                raise RuntimeError(f"prepare-only did not emit exactly one boot data window line: {boot_data_lines!r}")
            expected_prefix = f"boot_data_window 1024 {boot_window_sha} "
            if not boot_data_lines[0].startswith(expected_prefix):
                raise RuntimeError(f"unexpected boot data window manifest line: {boot_data_lines[0]!r}")
            if window_path.resolve().as_posix() not in boot_data_lines[0]:
                raise RuntimeError("boot data window manifest did not use the resolved input path")
            evidence = json.loads((output_dir / "handoff-evidence.json").read_text(encoding="utf-8"))
            if evidence["boot_data_window"] != {
                    "path": window_path.resolve().as_posix(),
                    "size": 0x400,
                    "sha256": boot_window_sha,
                    "profile_identity": boot_window_profile,
                    "evidence": boot_window_evidence}:
                raise RuntimeError(f"unexpected boot data window evidence: {evidence['boot_data_window']!r}")
            scratch_lines = [line for line in manifest if line.startswith("boot_data_scratch ")]
            if len(scratch_lines) != 1 or not scratch_lines[0].startswith("boot_data_scratch 2560 356 "):
                raise RuntimeError("prepare-only lost source-bounded scratch declaration")
            if evidence["boot_data_scratch"]["initial_bytes_known"] is not False:
                raise RuntimeError("prepare-only invented initialized scratch bytes")

        missing_scratch_window = run_boot_prepare(
            "--recipe", "reboot-producer", "--module-input", "personalized",
            "--boot-data-scratch-profile", scratch_profile,
            "--boot-data-scratch-evidence", "source extent")
        if missing_scratch_window.returncode == 0 or "scratch requires" not in missing_scratch_window.stderr:
            raise RuntimeError("prepare-only admitted scratch without staged boot data")

        with tempfile.TemporaryDirectory(prefix="psprecomp-boot-layout-bootdata-reject-") as directory:
            root = Path(directory)
            window_path = root / "bootdata.bin"
            short_path = root / "short.bin"
            window_path.write_bytes(boot_window_bytes)
            short_path.write_bytes(boot_window_bytes[:-1])
            missing_profile = run_boot_prepare(
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--kirk-latency-cycles", "7",
                "--boot-data-window", str(window_path),
                "--boot-data-evidence", boot_window_evidence,
            )
            if missing_profile.returncode == 0 or "requires a file, profile identity, and evidence" not in missing_profile.stderr:
                raise RuntimeError("prepare-only admitted an incomplete boot data window tuple")
            prefix_bootdata = run_boot_prepare(
                "--recipe", "reboot-prefix",
                "--boot-data-window", str(window_path),
                "--boot-data-profile", boot_window_profile,
                "--boot-data-evidence", boot_window_evidence,
            )
            if prefix_bootdata.returncode == 0 or "only valid with --recipe reboot-producer" not in prefix_bootdata.stderr:
                raise RuntimeError("prefix recipe admitted a boot data window")
            short_bootdata = run_boot_prepare(
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--kirk-latency-cycles", "7",
                "--boot-data-window", str(short_path),
                "--boot-data-profile", boot_window_profile,
                "--boot-data-evidence", boot_window_evidence,
            )
            if short_bootdata.returncode == 0 or "1024 through 4194304 bytes" not in short_bootdata.stderr:
                raise RuntimeError("prepare-only admitted an undersized boot data window")
            output_dir = root / "boot"
            output_dir.mkdir()
            alias_path = output_dir / "handoff.txt"
            alias_path.write_bytes(boot_window_bytes)
            alias_bootdata = run_boot_prepare(
                "--output-dir", str(output_dir),
                "--recipe", "reboot-producer",
                "--module-input", "personalized",
                "--kirk-latency-cycles", "7",
                "--boot-data-window", str(alias_path),
                "--boot-data-profile", boot_window_profile,
                "--boot-data-evidence", boot_window_evidence,
            )
            if alias_bootdata.returncode == 0 or "aliases a launcher output" not in alias_bootdata.stderr:
                raise RuntimeError("prepare-only admitted a boot data window aliasing launcher output")
            if alias_path.read_bytes() != boot_window_bytes:
                raise RuntimeError("boot data window alias rejection modified the aliased output path")

        public_tag_source = ROOT.parent / "refs/pspdecrypt/PrxDecrypter.cpp"
        if public_tag_source.is_file():
            with tempfile.TemporaryDirectory(prefix="psprecomp-postipl-seed-") as directory:
                root = Path(directory)
                output_dir = root / "seed"
                derived = run_postipl_seed("--output-dir", str(output_dir))
                if derived.returncode != 0:
                    raise RuntimeError(derived.stderr)
                window_path = output_dir / "boot-data.bin"
                evidence_path = output_dir / "seed-evidence.json"
                window = window_path.read_bytes()
                evidence = json.loads(evidence_path.read_text(encoding="utf-8"))
                if len(window) != 0x400 or hashlib.sha256(window).hexdigest() != evidence["window_sha256"]:
                    raise RuntimeError("post-IPL seed helper emitted inconsistent window identity")
                if window[0:0x200] != bytes(0x200) or window[0x210:] != bytes(0x400 - 0x210):
                    raise RuntimeError("post-IPL seed helper wrote outside the bounded callback seed slice")
                if (evidence["schema"], evidence["hardware_observed"], evidence["physical_base"],
                        evidence["seed_offset"]) != (
                        "psprecomp.postipl-seed-input.v1", False, "0x1fc00000", "0x200"):
                    raise RuntimeError(f"unexpected post-IPL seed evidence boundary: {evidence!r}")
                mutated_reboot = root / "mutated-reboot.bin"
                mutated = bytearray(REBOOT.read_bytes())
                mutated[0x120A0] ^= 1
                mutated_reboot.write_bytes(mutated)
                failed_mutation = run_postipl_seed(
                    "--reboot", str(mutated_reboot),
                    "--public-tag-source", str(public_tag_source),
                    "--output-dir", str(root / "mutation-output"),
                )
                if failed_mutation.returncode == 0 or "reboot differs from the pinned" not in failed_mutation.stderr:
                    raise RuntimeError("post-IPL seed helper admitted a mutated reboot image")
                short_source = root / "short-tag-source.cpp"
                short_source.write_bytes(public_tag_source.read_bytes()[:-1])
                failed_size = run_postipl_seed(
                    "--reboot", str(REBOOT),
                    "--public-tag-source", str(short_source),
                    "--output-dir", str(root / "short-output"),
                )
                if failed_size.returncode == 0 or "seed source size differs" not in failed_size.stderr:
                    raise RuntimeError("post-IPL seed helper admitted a wrong-size public source")
                alias_output = root / "alias-output"
                alias_output.mkdir()
                alias_reboot = alias_output / "boot-data.bin"
                alias_reboot.write_bytes(REBOOT.read_bytes())
                failed_alias = run_postipl_seed(
                    "--reboot", str(alias_reboot),
                    "--public-tag-source", str(public_tag_source),
                    "--output-dir", str(alias_output),
                )
                if failed_alias.returncode == 0 or "seed output aliases a source input" not in failed_alias.stderr:
                    raise RuntimeError("post-IPL seed helper admitted an output path aliasing a source")

        missing_latency = run_boot_prepare("--recipe", "reboot-producer", "--module-input", "personalized")
        if missing_latency.returncode == 0 or "--kirk-latency-cycles is required" not in missing_latency.stderr:
            raise RuntimeError("personalized mode admitted a missing KIRK latency seed")
        zero_latency = run_boot_prepare("--recipe", "reboot-producer", "--module-input", "personalized",
                                        "--kirk-latency-cycles", "0")
        if zero_latency.returncode == 0 or "--kirk-latency-cycles must be positive" not in zero_latency.stderr:
            raise RuntimeError("personalized mode admitted a nonpositive KIRK latency seed")
        stray_latency = run_boot_prepare("--recipe", "reboot-producer", "--module-input", "encrypted",
                                         "--kirk-latency-cycles", "1")
        if stray_latency.returncode == 0 or "--kirk-latency-cycles is only valid" not in stray_latency.stderr:
            raise RuntimeError("non-personalized mode admitted a KIRK latency seed")
        prefix_latency = run_boot_prepare("--recipe", "reboot-prefix", "--kirk-latency-cycles", "1")
        if prefix_latency.returncode == 0 or "--kirk-latency-cycles is only valid" not in prefix_latency.stderr:
            raise RuntimeError("prefix mode admitted a KIRK latency seed")
        prefix_personalized = run_boot_prepare("--module-input", "personalized")
        if prefix_personalized.returncode == 0 or "requires --recipe reboot-producer" not in prefix_personalized.stderr:
            raise RuntimeError("prefix mode silently ignored personalized input")
        overflow_latency = run_boot_prepare("--recipe", "reboot-producer", "--module-input", "personalized",
                                           "--kirk-latency-cycles", "9223372036854775808")
        if overflow_latency.returncode == 0 or "signed 64-bit launcher limit" not in overflow_latency.stderr:
            raise RuntimeError("prepare-only admitted an out-of-range latency")

        with tempfile.TemporaryDirectory(prefix="psprecomp-boot-layout-predecrypt-mutated-") as directory:
            root = Path(directory) / "F0"
            copy_selected_predecrypt_modules(root)
            sysmem = root / "kd/sysmem.prx"
            data = bytearray(sysmem.read_bytes())
            data[0x10] ^= 1
            sysmem.write_bytes(data)
            failed = run_derivation("--module-input-root", str(root))
            if failed.returncode == 0 or "pre-decrypt profile inventory" not in failed.stderr:
                raise RuntimeError("mutated selected wrapper was admitted as a valid pre-decrypt input")

        with tempfile.TemporaryDirectory(prefix="psprecomp-boot-layout-predecrypt-missing-") as directory:
            root = Path(directory) / "F0"
            copy_selected_predecrypt_modules(root)
            (root / "kd/loadcore.prx").unlink()
            failed = run_derivation("--module-input-root", str(root))
            if failed.returncode == 0 or "pre-decrypt profile inventory" not in failed.stderr:
                raise RuntimeError("missing selected wrapper was admitted as a valid pre-decrypt input")

        with tempfile.TemporaryDirectory(prefix="psprecomp-boot-layout-predecrypt-malformed-") as directory:
            profile = Path(directory) / "bad-profile.json"
            profile.write_text('{"schema":"wrong"}\n', encoding="utf-8")
            failed = run_derivation("--module-input-root", str(EXTRACT_ONLY_F0),
                                    "--predecrypt-profile", str(profile))
            if failed.returncode == 0 or "pre-decrypt profile inventory does not match the pinned reviewed file digest" not in failed.stderr:
                raise RuntimeError("malformed pre-decrypt profile was admitted")

        with tempfile.TemporaryDirectory(prefix="psprecomp-boot-layout-predecrypt-paired-tamper-") as directory:
            root = Path(directory) / "F0"
            copy_selected_predecrypt_modules(root)
            sysmem = root / "kd/sysmem.prx"
            data = bytearray(sysmem.read_bytes())
            data[0x10] ^= 1
            sysmem.write_bytes(data)
            profile_data = json.loads(PREDECRYPT_PROFILE.read_text(encoding="utf-8"))
            tampered = next(item for item in profile_data["selected_vsh_modules"]
                            if item["path"] == "/kd/sysmem.prx")
            tampered["sha256"] = hashlib.sha256(bytes(data)).hexdigest()
            bad_profile = Path(directory) / "matching-tampered-profile.json"
            bad_profile.write_text(json.dumps(profile_data, indent=2, sort_keys=True) + "\n",
                                   encoding="utf-8")
            failed = run_derivation("--module-input-root", str(root),
                                    "--predecrypt-profile", str(bad_profile))
            if failed.returncode == 0 or "pre-decrypt profile inventory does not match the pinned reviewed file digest" not in failed.stderr:
                raise RuntimeError("paired wrapper/profile tamper was admitted")

    key_source = ROOT.parent / "refs/pspdecrypt/libkirk/kirk_engine.c"
    if key_source.is_file():
        with tempfile.TemporaryDirectory(prefix="psprecomp-kirk-key-profile-") as directory:
            temporary = Path(directory)
            command = [sys.executable, str(ROOT / "tools/boot/derive_kirk_key_profile.py")]
            output = temporary / "keys"
            result = subprocess.run(command + ["--output-dir", str(output)],
                                    capture_output=True, text=True)
            if result.returncode:
                raise RuntimeError(result.stderr)
            data = (output / "kirk-static-keys.bin").read_bytes()
            evidence = json.loads((output / "key-evidence.json").read_bytes())
            if (len(data) != 32 or hashlib.sha256(data).hexdigest() !=
                    "89b6742683a978dab4674a1f14480e257aa542116eac1192cb431758538f6a05"):
                raise RuntimeError("KIRK static key extraction confused table rows and hardware slots")
            if (evidence["command7"]["reference_table_row"] != 0x43 or
                    evidence["command7"]["hardware_keyslot"] != 0x47 or
                    evidence["hardware_observed"]):
                raise RuntimeError("KIRK key profile lost numbering/provenance distinction")
            mutated = bytearray(key_source.read_bytes())
            mutated[100] ^= 1
            source = temporary / "changed.c"
            source.write_bytes(mutated)
            failed = subprocess.run(command + ["--source", str(source), "--output-dir", str(output)],
                                    capture_output=True, text=True)
            if failed.returncode == 0 or (output / "kirk-static-keys.bin").read_bytes() != data:
                raise RuntimeError("invalid key source was accepted or modified existing profile")
            alias = temporary / "alias"
            alias.mkdir()
            alias_source = alias / "kirk-static-keys.bin"
            original_source = key_source.read_bytes()
            alias_source.write_bytes(original_source)
            failed = subprocess.run(command + ["--source", str(alias_source), "--output-dir", str(alias)],
                                    capture_output=True, text=True)
            if failed.returncode == 0 or alias_source.read_bytes() != original_source:
                raise RuntimeError("key extraction output/source alias was not rejected before writes")

    protect_probe = subprocess.run(
        [sys.executable, str(ROOT / "tools/boot/derive_boot_layout.py"),
         "--protect", "0x88100000:0x1000:0x20"],
        cwd=ROOT, text=True, capture_output=True, check=False)
    if protect_probe.returncode == 0 or "nonempty protect entries are not enabled" not in protect_probe.stderr:
        raise RuntimeError("nonempty protect entries must fail closed until stride normalization is audited")

    print("boot layout derivation validated against independently parsed firmware inputs")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
