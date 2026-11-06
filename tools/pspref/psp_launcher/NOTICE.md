# PSPLLR launcher integration

This adapter uses shared recomp-ui at
`ccc186e097b362555292b157ffd303abcea26fbf`, under its retained MIT license.
The thin provider and bounded hex handoff follow XboxLLR's native launcher at
`08983f6777fdab8dd2a5412ad3fe52caaaf313be`; its original notices remain applicable.
PSPLLR additions are MIT licensed: PSP SystemProfile, authored wave styling and
vector button glyphs, private profile/session bridge and typed mod handoff.
No Sony controller image, game artwork or firmware is included.

Preparation patches only a private exported copy of the pinned shared source.
Other console profiles and the shared reference checkout remain unchanged.
Binary distributions must include matching prepared shared/adapter source,
the prepared manifest, shared license, ImGui/stb/tinyfiledialogs and bundled font
notices. Runtime dependencies retain their own licenses. UI implementation is
not PSP runtime, enhancement, performance or counterpart qualification.
