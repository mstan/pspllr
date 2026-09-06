# Boot handoff contract

The canonical interpreter executable and current bounded reboot-prefix recipe
are documented in `BOOT_RECOVERY.md`. That exploratory recipe uses an explicit
Status input sample and stops before the first boot argument read at
`0x886029a8`, after its own stack and BSS initialization. It is not a completed synthetic IPL handoff or M1.5 validation.

The default boot is an explicitly bounded clean-room synthesis of the state the
IPL hands to the LLE kernel. It transforms the user's exact firmware inputs; it
does not replace the kernel, module loader, or later initialization behavior.

Every synthesized field is listed with source bytes, rule, model/firmware
version, and provenance. Permitted state is limited to the documented handoff:
CPU/COP0, loadcore-relevant RAM, interrupt controller, clocks, KIRK state, and
module input buffers. Post-decryption kernel snapshots and values copied from a
later successful boot are forbidden.

The opt-in full pre-IPL/IPL/NAND path is the validation counterpart. At M1.5,
the synthetic path must reach one named manifest-backed checkpoint across CPU
state, relevant memory, devices, clocks, KIRK, and module buffers. When the
optional full-boot inputs are present and that path is enabled, it must match
the same checkpoint field for field. Any mismatch remains a bootstrap defect;
later kernel progress cannot waive it, while absent optional inputs do not
block the synthetic path.

The machine-profile digest identifies firmware manifest, `01g`, 6.61, 32 MiB
RAM, idstorage choice, and optional pre-IPL input. Boot artifacts and oracle
records carry that digest. The real Init profile later derives its module order
from the user's `pspbtcnf`, never from a compiled hardcoded list.

Cold-boot register and early-checkpoint probes for the user's PSP-1000 are
tracked as `HW-BOOT-001` in `HARDWARE_ORACLE.md`; they validate the optional
full-boot path, while the default synthetic handoff and provenance work
continue unless a queued reset value becomes guest-observable. The separate
`HW-BOOT-002` item owns the mandatory M2b Real Init module-sequence oracle.
