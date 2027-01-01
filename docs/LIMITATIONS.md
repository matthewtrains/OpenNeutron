# Known limitations

- Playing through whole levels has not been verified yet.
- Graphics: reading the picture back from the graphics card (EFB peeks), logic operations, depth textures and
  fog range adjustment are not implemented. No scene tested so far uses them.
- Upscaled textures: whole-screen pictures (title and loading screens) and six small textures stored in an unusual
  format keep their original look. Small print that was never readable does not become readable.
- 4K movies: enlarged from 640 x 480 recordings, so faces and small print far away get cleaner edges but no new detail, and
  very blurred or fast scenes stay soft. Making them needs a graphics card with Vulkan; playing them needs one that decodes
  H.264 in 2880 x 2160. A picture that is not ready in time is shown in its original size.
- 120 and 240 fps: the game itself still updates at its original rate (up to 60 times a second, 20 in some levels). The
  extra pictures are blended from its own, which adds up to one game update of delay. Movies stay at their own rate.
- 16:9: movies recorded in 4:3 keep that shape. Menus keep the original width in the middle of the picture; health and other
  displays are at the edges.
- Distant models: the games always get their most detailed ones, except Sheen in the bonus level of Attack of the Twonkies.
- "Tutorial messages: Off" is there for Attack of the Twonkies only. It skips the lessons in Jimmy's lab, not the short
  remarks of the characters in later levels.
- Changing the settings during play: a different Jimmy shows the next time the game is started.
- Smooth movement averages poses over a few fields, so very quick gestures reach slightly less far than in the original.
- The newer Jimmy needs the player's own Attack of the Twonkies disc. He has no backpack.
- The real neighborhood outside the windows needs the player's own Attack of the Twonkies disc. It is only a view: nobody can go there.
  Enhanced: with upscaled textures made for that game, it uses those; without them, the ones from the disc. Its surfaces are prepared in the background the first time
  (about 10 seconds; kept in `save/street*.shader`), and until then the neighborhood looks as in that game. Shadows are of things standing still: grass and leaves cast none. The painted clouds are replaced; the sky behind them is the original.
  Glass that the game draws before the room behind it (the enemies' domes) is drawn after it here: in the original the outdoors show through the walls there.
  The planters on the patio have their bricks standing on end in the original model; the enhanced look lays them flat. Windows, doors and the garage door have depth in the picture, not raised geometry.
  Trees and grass far down the street have less detail.
  Checked: kitchen, dining room, living room, front door, Jimmy's bedroom; other rooms upstairs were not seen.
- Soft shadows in the rooms (Boy Genius) are worked out from the picture itself: something outside the picture casts none. They are new, and the
  kitchen, dining room, hall and lab are what was checked. F2 switches them together with the enhanced look outside; there is no setting of their own yet.
- Boy Genius: mouths follow the voice for lines in the level speech files. Movies are finished recordings: their mouths are not changed.
- PlayStation controllers: DualShock 4, DualSense and DualSense Edge.
  Vibration is sent when the game asks for it, but has not been tried on a real controller yet.
- The floating-point status register does not record result classes or inexact results. Computed values are exact.

# Saves

Each game has its own memory card, `save/memcard_a.raw`. A new card is made ready to use, so the games do not ask to format it. The card is written shortly
after the game stops saving, and the new file replaces the old one only when it is complete. `memcard_a.raw.backup` is the card as it was when the game was
last started. If the card file is damaged, it is kept as `memcard_a.raw.damaged` and the backup is used. Slot B has no card.

# Diagnostics

Command line: `--log file`, `-v`, `--headless --fast`, `--fields n`, `--shots n dir`, `--input script`,
`--fps 60-240`, `--jimmy file` (newer Jimmy, from the `common.pak` of Attack of the Twonkies), `--mute`, `--volume 0-100`, `--no-rumble`,
`--invert-x`, `--invert-y`, `--mouse-speed percent`, `--no-hints` (no tutorial messages), `--textures-off`, `--movies-off`,
`--outside file` (the neighborhood outside the windows of Jimmy's house, from the `NhoodN.pak` of Attack of the Twonkies),
`--outside-textures dir` (that game's upscaled textures), `--outside-plain` (the neighborhood without the enhanced look),
`--jimmy-off`, `--outside-off` (known, but switched off until the settings during play switch them on),
`--scale 1-8`, `--wide` (16:9), `--original-animation`,
`--textures dir` (sharper textures), `--extract-textures dir` (write the disc's textures there and stop),
`--movies dir` (4K movies), `--make-movies dir upscaler-dir` (make them there and stop; goes on where it was stopped).
An input script line is `<field> <duration> <buttons, stick=x,y or cstick=x,y>`.

| Variable | Effect |
|---|---|
| `JN_STATS=n` | Frame-time statistics from field n |
| `JN_SAMPLE=n` | Which host functions take the time, from field n |
| `JN_PROF=n` | Which guest addresses are dispatched, from field n |
| `JN_DRAWDUMP=n` | List every draw of field n |
| `JN_SHOTFROM=n` | Start `--shots` at field n |
| `JN_RAMSEQ=dir,n,count` | Save main memory on consecutive fields |
| `JN_TEXDUMP=dir` | Write every texture the game uses to dir |
| `JN_SHOTSCALE=1-4` | Size of `--shots` pictures, times 640x480 |
| `JN_BOOTSHOTS=dir,ms` | Save what the window shows during the boot animation, every ms milliseconds |
| `JN_MENU=n:keys` | Work the settings menu at field n: `O` open or close, `U` `D` `L` `R` `A`, `.` waits a third of a second |
| `JN_POKE=n:address=hex` | Change memory on field n; several with commas |
| `JN_EXTRA=x` | How much wider than 16:9 the games look for things to draw (default 1.35) |
| `JN_POPS=1` | List what appears or disappears between pictures |
| `JN_NOMOUTH=1` | Leave the mouths as the game animates them |
| `JN_NOSPECIAL=1` | Draw everything with the one general shader |
| `JN_JIMMYHIDE=bits` | Which of the original Jimmy's meshes the newer one replaces (default 3) |
| `JN_NOIDLE=1` | Simulate the idle loop instead of skipping it |
