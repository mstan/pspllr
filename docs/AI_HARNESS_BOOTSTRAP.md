# PSPSRecomp AI Harness Bootstrap (Ox Alpha / OpenRouter + OpenCode)

This repository is configured for long-horizon AI work on `psprecomp` using
OpenCode + OpenRouter with `stealth/ox-alpha`.

## 1) One-time setup already done for you

- Installed OpenCode CLI:
  - `opencode --version` => `1.18.21`
- Added global OpenCode model config at:
  - `C:\Users\<you>\.config\opencode\opencode.json`
- Added OpenRouter auth scaffold at:
  - `C:\Users\<you>\.local\share\opencode\auth.json`

## 2) Add your real OpenRouter API key

Edit this line in:

`C:\Users\<you>\.local\share\opencode\auth.json`

```json
"key": "sk-or-v1-..."
```

Then verify:

```powershell
opencode auth list
```

## 3) Start OpenCode with Ox Alpha

```powershell
cd F:\Projects\psprecomp
opencode
# In OpenCode: /models -> pick openrouter/stealth/ox-alpha
```

If the model is missing in the picker, restart OpenCode once after saving the config.

## 4) Branch-first work rule (required)

For any substantive pspsrecomp work:

1. Create and use a dedicated branch:
   ```powershell
   git checkout -b ai/pspsrecomp-oxalpha-burndown
   ```
2. Commit frequently with clear, scoped messages.
3. If the result quality is poor, drop/revert by ending branch work quickly:
   ```powershell
   git switch main
   ```
   (or your baseline branch), then archive or reset the feature branch.

## 5) Beads note for every new effort

This repo follows the central Beads database at:

- `F:\Software\beads\issues` (`mstan/beads-issues`)
- Use labels:
  - `scope:system`, `scope:game`, `scope:meta`
  - `system:<name>`, `game:<name>` or `project:<name>`
  - `repo:psprecomp`
- Create/update a ticket before substantive engineering work.

## 6) Kickoff prompt to paste into the new harness

```
You are working on F:\Projects\psprecomp to do a long pspsrecomp burndown.
Start a clean branch before changing code:

git checkout -b ai/pspsrecomp-oxalpha-burndown-YYYYMMDD

Use this model session as read-only for planning and planning-branch design, then
work only under that branch for all edits.

Primary goals for this session:
1) Bring the project from current state toward "standing up pspsrecomp" with
   incremental, buildable progress.
2) Prioritize root plan and constitutional docs over expedient hacks:
   CLAUDE.md, PRINCIPLES.md, DEBUG.md, PLAN.md.
3) Never edit generated output or artifacts in generated/.
4) Avoid stubs, ad-hoc shortcuts, and speculative behavior.
5) Preserve branch cleanliness: every set of logical changes must be committed with
   a short message and notes.

Project policy reminders:
- Machine model target: PSP-1000 recompiled 6.61 (as in current project scope).
- Work done in this branch only; if it stalls, switch back to baseline branch and
  close the branch.

Before starting any new issue: check/create a Beads ticket in F:\Software\beads\issues
with labels including repo:psprecomp and the correct system/game/project scope.

Run the following at start of each coding day:
- git status
- git log --oneline -n 5
Then begin with one small, reversible change and report assumptions, risk, and
the first expected failing gate.
```

