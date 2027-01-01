// Everything the runtime needs to know about one specific game.
#define GAME_ID "GJNE78"
#define GAME_TITLE "Jimmy Neutron: Boy Genius"
#define GAME_DEFAULT_EXC_HANDLER 0x801228A0u  // OSDefaultExceptionHandler
#define GAME_IDLE_PC 0x80126EC4u              // SelectThread waiting for a runnable thread
#define GAME_TOTEMTECH 1                      // jimmy.c knows this engine: talking mouths and the newer Jimmy
#define GAME_KEY_X 'E'                        // talk
#define GAME_KEY_Y 'Q'                        // drop
#define GAME_CAMERA 0x8031D4D4u      // the direction the camera looks in, and from +20 where it is
#define GAME_CULL_TAN 0x80234264u             // tan(), as called where the camera's view volume is made
#define GAME_CULL_TAN_LR 0x8019264Cu
#define GAME_HUD_ICON 64                      // the status display is made of icons of this size
#define GAME_MEMCPY 0x8000551Cu
// HVQM4, the movie library: InitDecoder(), InitSeqObj(seq, info), BuffSize(seq), SetBuffer(seq, work), Decode{I,P,B}pic(seq, data, out, older, newer)
#define GAME_HVQM 0x80243894u
#define GAME_R2 0x802D23E0u
#define GAME_R13 0x802D1440u
