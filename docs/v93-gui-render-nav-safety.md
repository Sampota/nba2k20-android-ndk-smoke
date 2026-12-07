# v93 GUI rendering and navigation safety

- Removes the custom hook on NavigationMenu_SlideOn_Back. The prior diagnostic hook inspected PROCESS_INSTANCE after the original handler returned, when the menu process may already have been popped or freed.
- Keeps native Back navigation entirely owned by the game.
- Makes text, horn-preview, and flame-preview shaders optional. Failure to compile a decorative shader no longer prevents the core panel rectangle renderer from initializing.
- Adds GL context and successful initialization diagnostics.
- Retains v92's fail-open touch forwarding and panel-only gesture capture.

Phone validation is still required. The v93 release must be tested for panel visibility, panel input, outside touch passthrough, and both Back transitions.