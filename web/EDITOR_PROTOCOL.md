# X0X editor protocol (SysEx over USB-MIDI)

The firmware side is `firmware/src/app/editor.c`. It is a subset of Felucca's editor protocol: INFO and PING,
so a tool can tell X0X is there and which version it runs. Felucca's parameter, preset, track and sample commands
belong to its own instrument and get no reply.

## Framing

A request is `F0 7D 46 4C <cmd> <args...> F7`:

- `7D` is the non-commercial SysEx ID.
- `46 4C` is "FL".

Every request gets exactly one reply, with the same header and the same `<cmd>`. Requests
the device does not understand get no reply. Every data byte is 7 bit. A string is ASCII
bytes, ended by a 0 byte.

## Commands

| cmd | Request args | Reply args |
| --- | --- | --- |
| 1 INFO | — | version string, three zero bytes, NSTEP, two zero bytes (Felucca's fields for engines and parameters: none here) |
| 11–14, 16 (gone) | any | the first argument (0 if none), then 1: refused |
| 15 (gone) | — | 0, 0: nothing to list |
| 25 PING | — | 0 |

Until 1.7, commands 11 to 16 loaded samples for a sample voice that was never built. They are gone, and the flash
they used is free. They still get a reply, so a tool from before 1.7 fails at once instead of waiting.
