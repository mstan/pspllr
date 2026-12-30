# Wide scenes

Widescreen for a title from a data file, without title code in the engine and without changing the
title's program or memory image.

The 3D gets a wider camera. The PSP's 480 columns then stand for a wider picture, so 2D would be
stretched over it; the engine draws it narrower, about the place it belongs to. Pictures without wide
3D (menus, movies, the engine's keyboard and save dialogs) keep the console's shape and are shown with
bars. The scene decides, not what lies over it: a dialog or a page over live 3D leaves the picture wide. Off, and in a window of the console's own shape or narrower, every value is the title's own.

## The file

`game.toml` names it beside the player's switch:

```toml
[launcher]
widescreen_feature = "title.enhancement.widescreen"   # a feature of mods/catalog.json with an "aspect" option
wide_scene = "mods/wide-scene.json"
```

```json
{"schema": "pspllr.wide-scene.v1",
 "aspect": [{"pc": "0x08801004", "register": 2}],
 "screen_matrix": [{"pc": "0x0880100c", "register": 16, "offset": 256}],
 "rules": [{"anchor": "left", "box": [-512, 0, 116, 272], "textures": ["256x256"], "whole_pixels": true}]}
```

- `aspect`: the second instruction of a `lui`/`ori` pair that loads 480/272 for the camera. The
  generator adds a call behind it that replaces the register with the selected shape. The build stops
  if the pair loads anything else.
- `screen_matrix`: an instruction that runs once the title's world-to-screen matrix (16 floats, row
  vectors, 480 columns) stands at `register` + `offset`. It is brought back to the native columns, so
  2D that follows a 3D point (target marks, bubbles, damage numbers) is placed with the middle and
  lands on that point. Leave it out if the title has no such matrix.
- `rules`: where 2D belongs. One draw of the title is one unit. The first rule that fits decides:
  `box` holds all corners in console pixels (left, top, right, bottom), `textures` lists sizes (`none`
  is untextured, `any` is the default), `uv` holds all texels, `whole_pixels` asks for corners on whole
  pixels, `covers` names an area inside `box` that the draw has to fill, `note` is for the reader.
  Anchors are `left`, `right`, `center`, `stretch`, and `native` for art made for the whole native
  screen: while it is drawn, the camera goes back to the console's shape as well.
  Without a rule, 2D as wide as the screen, moved by at most 8 pixels, is stretched (fades, flashes, glows) and everything else
  keeps its size about the middle.

## What it does not touch

The added calls replace a register and one matrix the title has just computed. The guest's code words
stay, so the compiled code runs without guard misses, and mods that write guest RAM or the loaded image
work as before. The rules are compiled into the few host units that place 2D; the game's compiled
shards do not depend on them, and only the shard with a named instruction changes when one is added.

Code: `tools/pspref/pspllr_wide_scene.py` (file, generator), `runtime/Core/PspllrWideScene.h`
(arithmetic), `runtime/patches/0015-wide-scene.patch` (draw engine). Tests:
`tools/pspref/pspllr_wide_scene_test.py`, `tests/pspref/wide_scene_contract.cpp`.
