# CP0 Status pending-timer probe

This kernel PRX is a design-bounded PSP probe for `beads-tud.29`. It induces a
future CP0 Count/Compare timer pending bit by writing Compare only, keeps the
Main IRQ latch disabled, records exact Status data-write readbacks while raw
Cause.IP7 is pending, restores original Status, restores original Compare, then
restores the IRQ latch last.

It never writes Count. It does not test Compare==Count, Count crossing Compare,
IRQ delivery, external hardware interrupt 5 sharing, user mode, or Media Engine
behavior. The reboot Status row is only a live no-op row; it is rejected before
Compare mutation unless `(Status & 0xffbffff9) == Status`.

The module writes one exclusive record:
`host0:/psprecomp_cp0_status_pending_timer_v1.bin`.

Do not load this on hardware until root accepts the exact source, ELF/PRX,
manifest, static inspection, and linked critical leaf tuple.
