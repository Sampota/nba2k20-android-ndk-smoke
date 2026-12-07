# v92 touch passthrough and GUI recovery

## Failure addressed

The v91 native touch proxy consumed every touch while the customization state was open, including touches outside the GUI and touches received before the GUI had successfully rendered. The v91 renderer also rejected a surface unless it matched `eglGetCurrentSurface(EGL_DRAW)`, an unnecessary gate for the surface passed by the existing `eglSwapBuffers` hook.

## v92 behavior

- The game's original touch handler receives all taps outside the currently rendered GUI panel.
- The GUI captures a touch only after its OpenGL renderer has initialized and the touch begins inside the panel bounds.
- A gesture that begins inside the panel remains captured by the GUI; unrelated gestures remain on the game input path.
- Invalid touch data is forwarded to the original handler rather than swallowed.
- The gameplay meter render is retained while the customization panel is open, then the GUI draws last.
- The renderer reports EGL context/surface, initialization, and successful-draw status through Android logcat.
- Single-channel GUI textures use the GLES 3 `R8/RED` format with alpha swizzling.

## Build target

`shotmeter_dobby_v92_touch_gui_agent`

Expected ARM64 artifact: `build-android/libshotmeter-v92.so`.

## Release gate

An ARM64 CI build and ELF inspection do not prove that the GUI works on the phone. Before replacing v90, install/test v92 on the matching game build and verify that the panel appears, panel taps work, outside touches still control the game, and the shotmeter draws during a shot.