PSP XMB / PSPLLR
Private Windows x64 candidate

Extract into its own folder. For the first launch, drag your admitted PSP 6.61
NAND folder (containing flash0 and flash1) onto Play.cmd. Alternatively place
that folder beside Play.cmd as nand-input. Firmware is not included.

The launcher copies flash0 and flash1 into a private UserData/nand profile.
It does not modify the source NAND. Later launches reuse the private profile;
double-click Play.cmd. Keep UserData when replacing this build. Existing private
settings are not replaced when another source folder is supplied.

Keyboard: arrows = D-pad; X = Cross; A = Circle; Z = Square; S = Triangle;
Q/W = L/R; Enter = Start; right Shift = Select; J/L/I/K = analog directions.
XInput A/B/X/Y map to Cross/Circle/Square/Triangle. Input follows focus.
Close the normal window to quit. Normal launches have audio enabled.

Native AOT with an interpreter residual and native Registry/HLE are selected.
JIT/IR execution is disabled. The maintained original Registry counterpart is a
separate build selection documented in Source. Old save states are disposable;
VSH state load remains unsupported. Preserve native settings and persistent files.

This private candidate covers the genuine XMB and bounded menu/persistence
checks. Full kernel/filesystem LLE, unsupported hardware/network features,
physical flash durability and complete delivery qualification remain open.
Licenses contains dependency notices; Source contains matching runtime and
dependency source with application build steps.
