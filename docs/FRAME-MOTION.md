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
- it was finished too late for any of its places. It still counts as the neighbour of the next one, so a
  slow moment costs only the pictures it hits.

A cut shows no picture in between: the camera's step in the middle of the scene is more than 0.3 screens
wide, or things that were all known a picture ago suddenly are not.

## What

**Drawn again.** The console gets its matrices apart from the vertices, bones included. While the feature is
on, the loop that runs the GE's commands keeps what every picture drew: the registers it changed, its vertices,
indices and palettes, and its matrices (`GPU/Common/PspllrFrameReplay`). A draw is the same as one of the picture
before when its vertices, count, type, primitive and texture are; several of the same go to the nearest
place. The picture in between is then the new one's own draws once more, through the same code, with world,
view, projection, texture and bone matrices part of the way. So characters are posed and not bent, edges
are real ones, and widescreen and internal resolution apply by themselves. All 2D is the newer picture's
and is drawn in its place in the order, under the fades that lie over it.

- Something new is seen from the camera in between, at the place it has. A part that is new on a body that
  is known, like a face with other eyes, moves with its bones.
- Draws that share bones or a place are one thing. When most of it would have crossed a quarter of the screen,
  or turned by more than 1.2 radians, it was put there: all of it stands where it is now.
- A camera that jumps by itself, like a mirror's, shows its scene as it is now.
- A sliding texture slides along. One that starts over does not run back.
- Vertices a title works out on the CPU, morph weights and lights are the newer picture's.

It is drawn into images of ours that take the place of the title's meanwhile (`PspllrFrameReplayHW.inl`).
The title may be drawing the next picture over the one before by then, so how the last two pictures left
each image is kept: a trail that a title makes from its last picture is made from that same one.
The console's registers, the renderer's bookkeeping and the palette are put back, nothing is read back, and
nothing is written to guest memory. Drawn again as it is, a picture is the same as the title's.

**Worked out from finished pictures.** The shared shader steps estimate the motion between two finished
pictures. That is for what cannot be drawn again: curved surfaces, immediate vertices, copies into or out of
its images, palettes it draws, pictures that go on from an image that was not kept, titles that write what they
draw to memory, and titles whose vertices are always new. It is softer on small fast things.

The step that works out the motion sees the scene without the title's 2D. The
draw engine tells the two apart: a perspective projection is 3D; 2D over nine tenths of the screen is a
fade, a glow or a picture drawn back, and belongs to the scene; the first other 2D after either makes a
copy of the scene as it is. Wherever the finished picture differs from that copy, the finished picture
is shown: HUD and text are the newer picture's, to the last bit.

A fade or a dimmed background drawn after the copy changes every pixel. When it has one color and its
blending depends on nothing else, the draw engine notes what it does, the copy is compared with that in
mind, and the scene moves on under it. Several add up. Any other one makes everything differ, so the title's
own pictures are shown until it ends.

If the title goes back to 3D after some of its 2D, the scene is copied again, up to six times a
picture. After that, and when something of the scene comes last, the finished picture stands for the
scene. Standing 2D is then recognised by its not changing, which is good for steady HUDs and less so
for moving ones.

## Where

`GPU/Common/PspllrFrameMotion.cpp` draws with thin3d only, and drawing again goes through the renderer in use. Neither holds code for one graphics API. A
device without texel fetches (OpenGL 2, OpenGL ES 2), or whose shader compiler refuses a step, says so
once and shows the title's pictures as before. Multisampled images are left alone as well.

Windows ships Direct3D 11 and Linux OpenGL. Developer builds on Windows accept `"graphics": "opengl"` in a
session, so that both can be looked at on one machine; player builds do not.

## Looking at it

`pspllr.motion.pictures` on the debugger answers with one row for every new picture since the start:
when it was due, how much time was left, the interval, what was decided and why, how many places were
used, whether they were drawn again and if not why, how many 3D draws there were and how many had a partner,
how many belonged to something that jumped, how far the scene moved, how often it was copied, what it cost, how
late the worst place was and how late the title's own picture was. The last 8192 are kept. Developer builds started with `PSPLLR_PRESENTED_PICTURES=<n>` also keep the last n pictures the
window showed, and `save` writes them to a folder: `T` the title's, `B` one in between, `R` the title's again,
`S` the scene of the `T` after it, without its 2D, `N` that `T` drawn again as it is, to compare the two.
`PSPLLR_NO_REDRAW=1` leaves only the pictures that are worked out.
