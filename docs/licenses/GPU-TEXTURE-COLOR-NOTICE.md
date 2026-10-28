# Texture-color reference and native adaptation

The original portable `GetTextureFunctionOutput` source is from PPSSPP,
`GPU/Software/Sampler.cpp`, commit
`31e94fcf68e55d4794e436236dfcde10c817c0fb`.

Copyright (c) 2017- PPSSPP Project.

The upstream source declares GNU GPL version 2.0 or later. Its original
copyright/license notice is emitted verbatim with the reference function by
`tools/pspref/ge/texture_color_reference.py`; its license text is retained in
[GPL-2.0.txt](GPL-2.0.txt).

The native HLSL adaptation and GPU harness in `tools/gow_native` are supplied
under [GPL version 3](GPL-3.0.txt), alongside the existing GPL GoW donor runtime.
The byte-domain equations retain the upstream operation, including primitive
color boosts, rounding, alpha behavior, color doubling and unknown-code aliases.
The reference function remains separate from the native implementation.

These development-only tools do not enter strict PSPRecomp runtime targets.
The private test executables, generated sources, game inputs and GPU captures
are not distributed by the repository.
