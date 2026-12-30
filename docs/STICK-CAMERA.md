# Stick cameras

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
deflection), `horizontal` and `vertical` (`normal` or `inverted`). The launcher passes them in the
session as `stick_camera`.

The second stick is the pad's right one, with the left one's dead zone and a straight response, or the
numeric keypad's 4, 6, 8 and 2. Input recordings and save states hold both sticks. The mouse does not
turn the camera yet.

Code: `tools/pspref/pspllr_stick_camera.py` (file, generator), `runtime/Core/PspllrStickCamera.h`
(turning), `runtime/patches/0020-second-stick.patch` (host). Tests:
`tools/pspref/pspllr_stick_camera_test.py`, `tests/pspref/stick_camera_contract.cpp`, `tools/pspref/host_pad_test.py`.
