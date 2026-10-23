# Native RTC callback-registration candidate provenance

This separately selected GPL-3.0-or-later candidate adds only the observed
same-owner `sceRtcRegisterCallback` / `sceRtcUnregisterCallback` behavior to the
selected native Kernel family. Its typed `sceKernelCreateCallback` handler is
an explicitly disclosed fixture-input provider in the same Kernel UID domain;
it is not an original ThreadMan implementation. Read-only callback and RTC
slot observers exist for paired comparison.

The public `rtc_registration_patch.py` contains the complete selected
derivation. The family receipt records hashes of the earlier private prototype
sources as historical provenance only; building this family does not require
those files or their former G: path. No firmware bytes or private test driver
are included.

Only the original-reference same-owner eight-call registration sequence is in
scope. Duplicate registration, cross-owner registration, overflow, callback
delivery, direct callback notification, callback deletion, and original
ThreadMan semantics stop as unqualified. RTC clock/alarm hardware behavior is
not implemented or claimed. Negative-only `PSP_RTC_INJECT_*` defines exist for
paired mutation checks.

The candidate is selected only with `--rtc-registration-family`, which
requires the Registry handle, worker-caller, category and key family selectors.
It shares the selected Kernel UID domain and is not linked into strict targets.
The complete GPL version 3 text and upstream notices accompany the build.
These comparison builds are not release-license clearance.
