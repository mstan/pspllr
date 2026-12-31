# Frame interpolation

Shows pictures between a title's own. The title keeps its speed, its input timing and its picture
rate; only what the window shows in between is new. Off, no part of it runs.

A title has it on its Mods page, as "Frame interpolation", with `frame_interpolation = true` under `[launcher]` in its
`game.toml`. For a title without that line it does not appear and nothing is added. The setting is that of the GameCube
framework: on unless turned off, "Display refresh" at first, or 60, 120, 144, 165 or 240 fps. A selection file names it with
`"frame_interpolation"`: `"display"` or any whole rate up to `"360"`; without it there is none.

"Display refresh" is the rate of the display the window is on, up to 360, and 60 if it is not known. A rate that is no
multiple of the title's works as well. The title's own pictures stay at their times and the ones in between are counted
back from the next of them, so one gap in each interval is shorter: at 75 for a title with 30, 6.7 ms and then twice 13.3.
Each picture shows the moment it is shown at, so movement keeps its speed.

## When

A picture is finished some time before it is due, and the host used to sleep through that wait. The
pictures in between are made in it and lead up to the new picture, from the one before it. While the wait is long
enough for all of them, the title's own are shown when they always were: nothing is later than without the feature.

Where the title leaves less time, everything is shown one field later, or as many as it takes, up to one interval
of the title's. Then the pictures whose time comes while the title already runs on wait in a queue, the title's
own among them, and the host runs the title in steps of 250 microseconds to show each at its time. It goes back
to a shorter delay after 300 pictures that did not need it, and at once when there is no 3D.

The title's own pictures are the ones it shows with the feature off, to the last bit. Where the draw engine is
flushed decides how vertices are rounded, so no flush may hang on the time here: the steps lie inside the same
sixtieths of a second that the title runs in without them and leave their ends where they are, each of those ends with a flush whether a picture is shown
or not, and a held picture whose time comes in the middle of a batch is shown with that batch set aside.
A new host frame also loads the palette again from the title's memory. That too happens where it does without the
feature, and not when a held picture is shown.
Drawing or showing a picture leaves the renderer's state to be set anew, and some of what the title's next draw is
worked out by, its time and its clipping among it, is only worked out again when something is marked for that. So
these marks are lent to the draw engine for the length of a flush (`Disturbed`, `Lend`, `TakeBack`) and the title's
own stay as they are without the feature.
The same goes for what the renderer notes when a picture is shown and when a host frame begins: which image was on
display, what was drawn since, how old images and textures are. It is noted at the end of each of those sixtieths, and
not for a held picture (`PspllrTurnEnd`, `PspllrRestoreNotes`).
A sixtieth that ends with the title's own picture held shows nothing, so the host frame goes on. A second one in the
same frame of the device would write its vertices over those already recorded (OpenGL, Vulkan). `pspllr.motion.state` counts that too.

The title's speed comes first. Only as many are made as nine in ten of the last pictures had time for, and as fit in
before it has to go on. With everything shown later anyway that may be 0.4 of a field after its own was due. When
that is fewer than the display could show, those are spread evenly. A picture that is late because the title lost
time, and those until it has caught up, do not count for the ones after them.

The rules are `retro_presentation/frame_motion.h` of recomp-presentation-core, shared with other
engines. A picture gets none in front of it when

- it has no 3D (movies, menus, story pictures), or has none that is newer than the last time;
- the interval to the picture before is not the one before that, or is longer than four fields;
- the size or the shape changed, a state was loaded, or the clock did not run evenly;
- there is no time to make one before the title has to go on. It still counts as the neighbour of the next one,
  so a slow moment costs only the pictures it hits.

A picture in which nothing moved, 3D or 2D, gets none either: it would be the new one shown early.

A cut shows no picture in between: the camera's step in the middle of the scene is more than 0.3 screens
wide, or things that were all known a picture ago suddenly are not.

## What

**Drawn again.** The console gets its matrices apart from the vertices, bones included. While the feature is
on, the loop that runs the GE's commands keeps what every picture drew: the registers it changed, its vertices,
indices and palettes, and its matrices (`GPU/Common/PspllrFrameReplay`). A draw is the same as one of the picture
before when its vertices, count, type, primitive and texture are. Several of the same go by the thing they belong
to, the one that shares their matrices, and all of its parts go to the same one before: the one it is known by from a part
of its own, or, as many as before and all near enough, the one in the same order, or the nearest if the next is at least twice
as far. Where that finds no more than half of them, like the echoes of a sword's stroke that come and turn by turns, they
stay as they are now, all of them, seen from the camera in between. The picture in between is then the new one's own draws once more, through the same code, with world,
view, projection, texture and bone matrices part of the way. So characters are posed and not bent, edges
are real ones, and widescreen and internal resolution apply by themselves. All 2D is the newer picture's
and is drawn in its place in the order, under the fades that lie over it. What of it moved is on its way too:

- A 2D draw is the same as one of the picture before when its order among its like, its primitive, count, texture,
  target and texture places are. Colours may differ, and are the newer ones: a glow that pulses stays on its mark.
- It moves as one stiff piece or not at all: a step, a turn of up to 45 degrees and an even change of size that bring
  every corner to within 0.1 of the console's pixels of where it was. A gauge that grows, or a quad the title bent, is as it is now.
- As it is now is also what went further than a quarter of the screen, what came to a place that something else had
  (the figures of a number), what has another of its like nearer to where it was, and what changed its order.
- One that did not move is the newer picture's to the last bit. One that only took a step goes by whole pixels of the
  rendered image, so it is as sharp as at its ends.

The corners are moved after everything else was worked out from where the title has them (`PspllrSlides.h`), in the
batch they were in. 2D that is placed by matrices is moved by its projection.

- Something new is seen from the camera in between, at the place it has. A part that is new on a body that
  is known, like a face with other eyes, moves with its bones.
- Draws that share bones or a place are one thing. When most of it would have crossed a quarter of the screen,
  or turned by more than 1.2 radians, it was put there: all of it stands where it is now.
- A camera that jumps by itself, like a mirror's, shows its scene as it is now.
- A sliding texture slides along. One that starts over does not run back.
- Vertices a title works out on the CPU, morph weights and lights are the newer picture's.

It is drawn into images of ours that take the place of the title's meanwhile (`PspllrFrameReplayHW.inl`).
How it is shown goes with a picture that is held: its size, the part of it on the screen and its shape. The title's image
may have the next picture begun in it by then, and has the console's own shape until wide 3D is drawn into that.
A title may be far into its next picture by then, and may have made a trail or a glow from its last one. So before
the first draw of a picture into an image, what is in it is kept; a picture that went on from it or read it gets
that. Draws that the title's list joins to one another are joined again, and a batch ends where the title's ended,
whatever ended it, as how a batch is rounded hangs on what is in it. What the title's draw was clipped by
goes with it for the same reason.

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
mind, and the scene moves on under it. Several add up. A rectangle has the color of its second corner, and
one that covers the picture by itself counts alone when smaller ones come in the same batch. Any other one
makes everything differ, so the title's own pictures are shown until it ends.

If the title goes back to 3D after some of its 2D, the scene is copied again, up to six times a
picture. After that, and when something of the scene comes last, the finished picture stands for the
scene. Standing 2D is then recognised by its not changing, which is good for steady HUDs and less so
for moving ones.

With a Visual Remix package on, every picture is remixed when it is made, those in between too, and that time
counts as part of making it ([VISUAL_REMIX.md](VISUAL_REMIX.md)).

## Where

`GPU/Common/PspllrFrameMotion.cpp` draws with thin3d only, and drawing again goes through the renderer in use. Neither holds code for one graphics API. A
device without texel fetches (OpenGL 2, OpenGL ES 2), or whose shader compiler refuses a step, says so
once and shows the title's pictures as before. Multisampled images are left alone as well.

It runs with every renderer a player can choose (`RENDERERS.md`): Direct3D 11, Vulkan and OpenGL on Windows, OpenGL on Linux.

## Looking at it

`pspllr.motion.pictures` on the debugger answers with one row for every new picture since the start:
when it was due, how much time was left, the interval, what was decided and why, how many places were
used, whether they were drawn again and if not why, how many 3D draws there were and how many had a partner,
how many belonged to something that jumped, how far the scene moved, how often it was copied, what it cost, how
late the worst place was and how late the title's own picture was, how many there would be with time enough, how
many fields later everything is shown and how many of those this picture needed. The last 8192 are kept. `pspllr.motion.shows` has one row for every picture
that was shown, the title's and the ones in between: when, and when it was meant to be. The last 16384 are kept.

Everything done for this feature between two draws of the title's stands inside a `Watch`. Developer builds take a
fingerprint of what the title's draws hang on before and after each: the GE's registers, the marks for what is to be
worked out again, what was worked out, the batch, the images, the palette, the textures, the GE's time. 24 fields in all.
`pspllr.motion.state` counts for every place how often it was looked at and how often something was left changed, names
the first field of the last ones, and has the fingerprint at the end of every sixtieth of a second, kept for the last
40960 and also with the feature off, so that two runs can be laid beside each other. Nothing may be left changed, and
the fingerprints with and without the feature are the same. `PSPLLR_NO_STATE_WATCH=1` turns it off where time is
measured; player builds never look.

Developer builds started with `PSPLLR_PRESENTED_PICTURES=<n>` also keep the last n pictures the
window showed, and `save` writes them to a folder: `T` the title's, `B` one in between, `R` the title's again,
`S` the scene of the `T` after it, without its 2D, `N` that `T` drawn again as it is. `N` has to be the title's own to
the last bit; `differ` in the rows is the number of pixels that are not, and `O` is the title's own then.
Reading them back submits what is recorded so far and can hide a fault that way. `PSPLLR_SHOWN_DIGESTS=1` only takes the
hash of every picture that was shown, without that: from OpenGL's finished window on Windows, right before it is shown,
otherwise from the image that was shown, once it was. `digests.csv` in the folder has them for the whole run.
`PSPLLR_PRESENTED_RING=<n>` (Direct3D 11) keeps the window's last n pictures on the graphics card and reads them only
for `save`, with the same files and `T`, `B`, `R` only. It does not make the run wait, so a run at the display's rate
and at a high resolution keeps its in-betweens; the other one makes it late, and late pictures get none.
`PSPLLR_NO_REDRAW=1` leaves only the pictures that are worked out, `PSPLLR_DISPLAY_RATE=<n>` stands for a display that
is not there.
