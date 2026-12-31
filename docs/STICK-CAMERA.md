# Stick cameras and mouse look

The PSP has one stick, so many titles turn the camera with a button and the D-pad. A title can put its
own camera on a pad's second stick from a data file, without title code in the engine and without
changing the title's program or memory image.

The title keeps its camera: the engine adds the stick's share to the angles where the title's program
adds its own step, once per update of the title, with the title's step, limits and reverse options. Where
the title does not let the player turn the camera, the program does not come to that place and the stick
does nothing. With the feature off, and in every title without one, the second stick is not read by the
title or delivered to it.

`game.toml` names the file beside the player's switch, a feature of `mods/catalog.json`:

```toml
[launcher]
stick_camera_feature = "title.controls.stick-camera"
stick_camera = "mods/stick-camera.json"
```

```json
{"schema": "pspllr.stick-camera.v1",
 "pc": "0x08801004", "register": 16, "moved": 18, "busy": 373,
 "turn": {"field": 488, "step": "0x08a0000c", "reverse": "0x08b0000f", "direction": 1},
 "tilt": {"field": 480, "step": "0x08a00010", "reverse": "0x08b00010", "direction": -1,
          "low": "0x08a00014", "high": "0x08a00018"}}
```

- `pc`: a plain instruction the title runs once per camera update when the player may turn the camera,
  before it looks at its own buttons. The call stands behind it.
- `register` holds the camera object there; `moved` is set to 1 when the stick moved the camera, as the
  title does for its own buttons.
- `busy`: offset of a byte that is not 0 while the title swings the camera round by itself. The stick
  then only tilts.
- `field`: offset of the angle in the camera, a float in radians. `step`, `low` and `high` are addresses
  of the title's own floats, `reverse` of its option byte. `direction` is the sign of the step for right
  (`turn`) and up (`tilt`) while that byte is 0.

The feature has the options `speed` (50, 75, 100, 150 or 200 percent of the title's step at full
deflection), `horizontal` and `vertical` (`normal` or `inverted`), and may have `mouse` (`off` or `on`).
The launcher passes them in the session as `stick_camera`, with `mouse` only when it is on.

The second stick is the pad's right one, with the left one's dead zone and a straight response, or the
numeric keypad's 4, 6, 8 and 2. Input recordings and save states hold both sticks.

## The mouse

With `mouse` on, the mouse turns the same camera, on Windows. `speed`, `horizontal` and `vertical` apply
to it as they do to the stick; at 100 percent one count is 0.002 radians, whatever the title's step is.

A stick says how fast to turn, a mouse how far. Its movement is therefore not made into a stick position,
which would lag and coast: it is added up, becomes guest input at the controller sample, and the title's
next camera update uses all of it once. Movement no update comes for within four samples is dropped, so
the camera does not swing round after a menu or a scene.

- A click in the game window, or M, takes the pointer: it is hidden and stays in the window.
- Escape or M gives it back, and so do losing the focus, the window's menu and the end of the session.
- A system dialog or the on-screen keyboard has the pointer free while it is up; the mouse turns the
  camera again after it.
- Movement from a pause of the session is dropped. The launcher never takes the pointer, and with the
  input source `none` neither does the game.

A recording holds the movement of each sample (`LOOK`), and a replay takes none from the host. Loading a
state drops movement that is on its way. An unattended session reads no mouse; the debugger's
`pspllr.mouse.send` (`x`, `y` in counts, positive `y` is down) sends movement down the same way behind a
click. With `mouse` off no mouse input is asked for, nothing is sampled and nothing is recorded.

Code: `tools/pspref/pspllr_stick_camera.py` (file, generator), `runtime/Core/PspllrStickCamera.h`
(turning, movement), `runtime/headless/PspllrMouseLook.h` (when the pointer is held),
`runtime/patches/0020-second-stick.patch` and `0025-mouse-look.patch` (host, controller sample),
`0002-game-services.patch` (recording). Tests: `tools/pspref/pspllr_stick_camera_test.py`,
`tests/pspref/stick_camera_contract.cpp`, `tools/pspref/mouse_look_test.py`,
`tests/pspref/mouse_look_contract.cpp`, `tools/pspref/host_pad_test.py`.
