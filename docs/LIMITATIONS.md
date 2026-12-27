# Known limitations

- Playing through whole levels has not been verified yet.
- Graphics: reading the picture back from the graphics card (EFB peeks), logic operations, depth textures and
  fog range adjustment are not implemented.
- The game runs at its original 60 frames per second. 120 fps is a goal, not a feature yet.
- On a display whose refresh rate is not a multiple of 60 Hz (165 Hz, for example), frames cannot be spaced
  evenly. 60, 120, 180 and 240 Hz displays are synchronized.
- PlayStation controllers: DualShock 4, DualSense and DualSense Edge. No rumble yet on any controller.
- The floating-point status register does not record result classes or inexact results. Computed values are exact.

# Diagnostics

Command line: `--log file`, `-v`, `--headless --fast`, `--fields n`, `--shots n dir`, `--input script`.
An input script line is `<field> <duration> <buttons or stick=x,y>`.

| Variable | Effect |
|---|---|
| `JN_STATS=n` | Frame-time statistics from field n |
| `JN_SAMPLE=n` | Which host functions take the time, from field n |
| `JN_PROF=n` | Which guest addresses are dispatched, from field n |
| `JN_DRAWDUMP=n` | List every draw of field n |
| `JN_SHOTFROM=n` | Start `--shots` at field n |
| `JN_RAMSEQ=dir,n,count` | Save main memory on consecutive fields |
| `JN_NOIDLE=1` | Simulate the idle loop instead of skipping it |
