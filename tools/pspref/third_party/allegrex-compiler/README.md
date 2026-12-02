# Allegrex instruction compiler

These two unmodified GPL-3.0 Python source files and their licence are vendored
from `DrummingBird1/gow-psp-recomp`, commit
`ef886b037bf936921835f563e03008dea87dfa3e`. `upstream.json` records their SHA-256
hashes, verified against that commit before copying. No game data is included.
The normal build uses this copy and does not fetch the compiler repository.

The engine's `xmb_aot.py` validates the files before use and adjusts the two
VFPU likely-branch decoder entries in memory; the vendored files stay unchanged.
