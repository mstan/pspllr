# Boot handoff contract

The default boot is an explicitly bounded clean-room synthesis of the state the
IPL hands to the LLE kernel. It transforms the user's exact firmware inputs; it
does not replace the kernel, module loader, or later initialization behavior.

Every synthesized field is listed with source bytes, rule, model/firmware
version, and provenance. Permitted state is limited to the documented handoff:
CPU/COP0, loadcore-relevant RAM, interrupt controller, clocks, KIRK state, and
module input buffers. Post-decryption kernel snapshots and values copied from a
later successful boot are forbidden.

The opt-in full pre-IPL/IPL/NAND path is the validation counterpart. At M1.5,
both paths must reach one named architectural checkpoint and match field for
field across CPU state, relevant memory, devices, clocks, KIRK, and module
buffers. Any mismatch remains a bootstrap defect; later kernel progress cannot
waive it.

The machine-profile digest identifies firmware manifest, `01g`, 6.61, 32 MiB
RAM, idstorage choice, and optional pre-IPL input. Boot artifacts and oracle
records carry that digest. The real Init profile later derives its module order
from the user's `pspbtcnf`, never from a compiled hardcoded list.
