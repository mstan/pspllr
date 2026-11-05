# Private 0.2.0 release

Owner request, November4,2026: commit PSPLLR and MaverickHunterXRecomp; retain
private repositories; deliver a PSPLLR developer toolkit, a separate PSP Menu,
and Windows/Linux Maverick Hunter X player releases. The selected PSPLLR product
split is **developer toolkit + PSP Menu**, following XboxLLR's release layout.

Repositories: `mstan/pspllr` and `mstan/MaverickHunterXRecomp`, both private.
Release tag: `v0.2.0` in each. Tags point at the completed release source commits;
native runtime origins and generated-source pins remain separate identities.
The protected strategy worktree/branch is outside this release.

Player assets:

| Repository | Windows x64 | Linux x86_64 |
|---|---|---|
| PSPLLR | PSPLLR-toolkit-windows-x64-0.2.0.zip | PSPLLR-toolkit-linux-x86_64-0.2.0.tar.gz |
| PSPLLR | PSPMenu-windows-x64-0.2.0.zip | PSPMenu-linux-0.2.0-x86_64.AppImage |
| MaverickHunterXRecomp | MaverickHunterXRecomp-windows-x64-0.2.0.zip | MaverickHunterXRecomp-linux-0.2.0-x86_64.AppImage |

Only verified current player/toolkit assets go to `G:/Nextcloud/Games/PSP`.
Matching platform source archives and checksums accompany the private GitHub
releases and player payloads. Staging, historical evidence and checksum sidecars
stay outside the delivery folder. Native saves/settings and running sessions are
preserved. Windows player data is portable `UserData`; Linux uses an external XDG
profile. Normal menus are windowed with normal audio. Automated QA is hidden and
muted. Fresh MHX defaults are widescreenOn, Fit to screen, IR1/SSAA1; saved explicit
choices survive updates. No CD Speed or Fast Loading release packages are added.

Required gates are actual standalone bundled-Python menu→native handoff, frozen
source/dependency/license closure, maintained build-selected reference
counterparts, archive inspection, private remote upload/download hash readback,
and final Nextcloud-copy hash verification. Windows source rebuilds and bounded
controls/resize/current-state checks are retained. The owner explicitly reduced
Linux acceptance during preparation: boot into the PSP menu, and reach MHX
stage-select/gameplay. No additional Linux cold source rebuild, save-state,
controller, quality or long gameplay matrix is required. XMB retains its intentional file
save-state guard for VSH mount ordering; in-place serializer verification and
continued control are distinct from unsupported XMB file-save/load claims.

The Windows MHX runtime is qualified Native15 (`1f4511d5...`,93 frozen files,
68,550 AOT sites), with reference16 retained. Native15 fixes the reproduced Sigma2
Storm Eagle retry softlock. The owner withdrew the Sigma1 missing-platform report.
The earlier unlocated04/81 model-binding crash remains a separate historical
report; broad whole-game, whole-firmware LLE and universal performance claims are
not made. Linux is a new native SDL3/OpenGL host and needs its own actual gates;
Windows evidence alone cannot qualify it. Steam Deck SSH is currently unavailable.

Both private `v0.2.0` releases are published and all six current player/toolkit
packages are delivered to `G:/Nextcloud/Games/PSP`. The
[verified delivery receipt](releases/0.2.0-delivery.json) records exact source
commits, published asset hashes, remote SHA/access checks and destination hashes.
Raw work/evidence remains outside Git in the private Source61 `release020*`
records; source-only packaging predecessors are superseded and were not delivered.
