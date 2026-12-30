# Frame interpolation

Shows pictures between a title's own. The title keeps its speed, its input timing and its picture
rate; only what the window shows in between is new. Off by default. Off, no part of it runs.

It is not finished and no Mods page offers it. A selection file turns it on with
`"frame_interpolation": "60"` or `"display"`.

## When

A picture is finished some time before it is due, and the host used to sleep through that wait. The
pictures in between are made and shown in it, so the title's own are shown when they always were. They
lead up to the new picture, from the one before it. Nothing is shown later than without the feature.

The rules are `retro_presentation/frame_motion.h` of recomp-presentation-core, shared with other
engines. A picture gets none in front of it when

- it has no 3D (movies, menus, story pictures), or has none that is newer than the last time;
- the interval to the picture before is not the one before that, or is longer than four fields;
- the size or the shape changed, a state was loaded, or the clock did not run evenly;
- it was finished too late for any of its places.

A cut is seen by the shader itself: the place in between then shows the new picture.

## What

The step that works out the motion sees the scene without the title's 2D. While the feature is on, the
draw engine tells the two apart: a perspective projection is 3D; 2D over nine tenths of the screen is a
fade, a glow or a picture drawn back, and belongs to the scene; the first other 2D after either makes a
copy of the scene as it is. Wherever the finished picture differs from that copy, the finished picture
is shown: HUD and text are the newer picture's, to the last bit. A fade drawn over the 2D as well makes
everything differ, so the title's own pictures are shown until it ends; one that changes nothing yet
does no harm.

If the title goes back to 3D after some of its 2D, the scene is copied again, up to six times a
picture. After that, and when something of the scene comes last, the finished picture stands for the
scene. Standing 2D is then recognised by its not changing, which is good for steady HUDs and less so
for moving ones.

## Where

`GPU/Common/PspllrFrameMotion.cpp` draws with thin3d only and holds no code for one graphics API. A
device without texel fetches (OpenGL 2, OpenGL ES 2), or whose shader compiler refuses a step, says so
once and shows the title's pictures as before. Multisampled images are left alone as well.

## Looking at it

`pspllr.motion.pictures` on the debugger answers with one row for every new picture since the start:
when it was due, how much time was left, the interval, what was decided and why, how many places were
used, how often the scene was copied, what it cost and how late the worst place was. The last 8192 are
kept. Developer builds started with `PSPLLR_PRESENTED_PICTURES=<n>` also keep the last n pictures the
window showed, and `save` writes them to a folder.
