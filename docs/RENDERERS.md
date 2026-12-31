# Renderers

A Windows build draws with Direct3D 11, Vulkan or OpenGL, a Linux build with OpenGL. All of them are in every build.
`tools/pspref/runtime/headless/PspllrRenderers.h` lists those of a build, the default first, and `--describe` names them
as `renderers`.

The player picks one on the launcher's Settings page, under Display, for every title. It is stored in the profile's
`launcher-state.json` as `renderer` when it is not the default, reaches the runtime as `graphics` in the session file, and
applies the next time the game starts. The launcher offers what the runtime it starts lists; where that is only one, the
page has no Display card.

## When one does not start

A driver can fail with an error or take the process with it. So with any other renderer than the default the runtime writes
`starting` to `<entry report>.renderer` before it touches that renderer, and `ready` once a picture was shown or the run
ended by itself. When a run fails with `starting` still there, the launcher says so, sets the choice back to the default and
starts the game with that. It says it once, because the default stays chosen.

## Window and threads

OpenGL draws on the thread that made the window, so the title runs on another one. Only the first may touch the window:
it handles the messages, shows the window and writes its title, also while no picture comes. Vulkan remakes its swapchain
between two frames of the device (`PspllrResizeSwapchain`), the other two are resized inside one.
