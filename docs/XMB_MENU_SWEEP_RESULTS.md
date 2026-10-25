# Corrected-model XMB sweep burndown

The current PSP-1000-configured owned-XMB fixture lists **33 top-level entries
and 42 Settings controls/modes** across eight categories. The
[corrected catalog](../tools/pspref/xmb_menu_inventory_model0.json) is separate
from the preserved historical mixed-model catalog. Connected Display and Skype
are absent. System Settings has Enable Flash Player and no UMD Cache. These
are observed fixture differences, not whole-model or retail-hardware claims.
The initial PSN walk counted Information Board twice after an OCR spelling
change; actual screenshots establish one entry, not four PSN items.

The first deeper traversal opens and cancels all seven Video controls,
Slideshow Speed, all three Theme controls, five Date/Time controls, three Power
Save controls, three Sound controls, three Security password challenges and
the RSS save-options selector. The later pass covers both Debug keyboard
fields and all twelve System entries. These **40 controls** have reviewed actual
selected/entered/returned images. Password-protected operations stop at the
authentication challenge; format/restore stop before confirmation, WMA/Flash
activation stops at the agreement, and no activation or setting change is
claimed. Ad Hoc Mode opens its channel page and cancels through its warning to
the XMB. Infrastructure Mode shows an internal initialization error and returns
to the XMB. Thus all **42 control/mode boundaries** are observed; Infrastructure
is an error outcome, not a working Internet provider. All existing staged
Flash1 files remain byte-identical after the cancel-only discovery session.

Remote Play shows its unregistered-system notice and returns. Internet Radio
opens its About item, and RSS Channel opens its Guide item; both return.
Information Board opens its country/region selector and cancels without choosing
a region. Internet Browser has no recognized entry after bounded observation.
PSN sign-up stays at its connection screen for 60 host seconds; the earlier
cancellation attempt reaches an internal network-error screen. Visual review
reads **8002013A**, while OCR repeatedly reports 80020134. The pinned error-code
table names 3A `SCE_KERNEL_ERROR_LIBRARY_NOT_YET_LINKED`; the actual caller/provider
cause and correct reference behavior remain unqualified. Infrastructure shows
the same displayed 3A code. These attempts do not establish working networking
or final PSN cancellation.
WLAN remains disabled, with no account, download or external-service operation.
These discovery results do not establish three complete fresh sweeps.

The [discovery receipt](reference-results/XMB-MENU-SWEEP-DISCOVERY-20261025.json)
pins the scoped evidence and first rejections. The passing
[930-second soak](reference-results/XMB-MODEL0-SOAK-20261025.json) remains separate.
No CPU body, HLE implementation, clock, renderer, memory/model default or owner
profile changes in this sweep work. Expanded-route native instruction coverage,
desktop performance and new LLE/HLE agreement remain unmeasured or unqualified.

## Recognition and workflow changes

The bounded driver can explicitly recognize a selected Settings label before
its value, including wrapped labels, within a reviewed text region. It retains
the same unique minimum edit-distance bound of two and rejects ambiguity. An
optional bounded selection wait sends no further input until the expected row
is recognized. Old whole-label behavior remains the default. The new mode
correctly classifies 71 actual retained row captures; wrong neighboring-label
expectations and unreadable/ambiguous labels reject.

Non-text palettes use an exact RGB region from a pinned actual reference image.
The driver verifies the reference before TCP/input and rejects a template that
already matches before entry. The Color palette matches twelve actual open
captures and rejects the selected-but-closed image. A shared chooser-panel
region independently distinguishes nine open selectors from their closed
controls. This is an operational widget check for this fixed orange/software
fixture, not an LLE or permitted rendering tolerance. Actual full images remain
the basis for semantic review.

Keyboard cancellation uses a separately selected full-image OCR threshold;
selected-row recognition keeps its original threshold. The original orange
mask loses white dialog text against the gray keyboard overlay. Actual text
and wrong-parent controls qualify threshold 210; the earlier threshold 220
rejection is preserved. Guarded Yes/cancel steps still require the actual
confirmation text before each button.

Submenus remember their last child. Reset each entered submenu with its reviewed
bounded child count before traversing it. A persistent supervised discovery
process avoids restaging the same input for each reviewed recognition fix;
failed clients stop sending input, retain their first images, and require review
before a separate guarded recovery. Qualification still requires three fresh
complete sweeps. Discovery captures and a clean shutdown are not that gate.
Network mode cancellation returns to the XMB, rather than the intermediate
mode selector. Its separately guarded workflows retain that actual return;
the earlier immediate-parent assertions stay failed. Internet Radio's About
item and RSS Channel Guide are newly reached child commands whose own launches
still need coverage.

Run the driver against a fresh isolated session using the frozen action
manifests and producers pinned in the receipt. Source tests are
`xmb_menu_prefix_test.py`, `xmb_menu_driver_test.py` and
`xmb_menu_model_test.py`; actual malformed specification and changed-template
CLI controls must reject before reading session state, creating output or
sending input. Retain private profiles, images, templates, producers and raw
failures as active evidence until superseded; do not commit or redistribute
owned firmware, screenshots or generated executables.
