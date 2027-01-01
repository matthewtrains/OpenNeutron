// Everything the runtime needs to know about one specific game.
#define GAME_ID "GJYE78"
#define GAME_TITLE "Jimmy Neutron: Attack of the Twonkies"
#define GAME_DEFAULT_EXC_HANDLER 0x8018F9F0u  // OSDefaultExceptionHandler
#define GAME_IDLE_PC 0x80194680u              // SelectThread waiting for a runnable thread
#define GAME_LOADER_WAIT 0x800C0FDCu          // the loader, waiting for its next turn; f1 = clock ticks waited so far
#define GAME_DRAW_POLL 0x801D1508u            // "has the graphics chip got this far?", from its first call to its return; r3 = answer
#define GAME_FIRST_MOVIE 0x80160BE0u          // the first start-up movie has been listed, in the object r31 ...
#define GAME_MOVIE_COUNT 14264                // ... which counts them here
#define GAME_BUTTON_SIGNS                     // its button pictures are found by their looks (buttons.c)
#define GAME_KEY_X 'Q'                        // the hypercube
#define GAME_KEY_Y 'E'                        // the button that uses what Jimmy stands by
#define GAME_VIEW_WINDOW 0x801BC510u          // RwCameraSetViewWindow
#define GAME_HUD_PLACE 0x8008E2E0u        // puts an item of the status display in its place: r4, r5 = which edge, f1, f2 = how far from it, ...
#define GAME_HUD_PLACE_LR 0x80144F9Cu     // ... as asked for when hud.xml is read
#define GAME_HINTS "Data/CometC.pak"      // the level whose scripts explain the controls (hints.c)
#define GAME_MEMCPY 0x80003540u
#define GAME_HANIM_UPDATE 0x801DC1B8u     // RpHAnimHierarchyUpdateMatrices(skeleton)
#define GAME_HANIM_APPLY 0x801DA0C4u
// HVQM4, the movie library: InitDecoder(), InitSeqObj(seq, info), BuffSize(seq), SetBuffer(seq, work), Decode{I,P,B}pic(seq, data, out, older, newer)
#define GAME_HVQM 0x8024BAECu
#define GAME_R2 0x803AC080u
#define GAME_R13 0x803AAAC0u
// The game stretches a movie's brightness while it copies it into a texture
#define GAME_MOVIE_Y(y) ((((y) - 17) * 274) >> 8)
