# Offered upstream to mpc-vst-plugins

## A bigger state chunk (CHUNK_MAX)

`wrapper/vst2_wrap.c` keeps a plugin's state chunk in a fixed `char chunk[8192]`. A Surge sound is the whole patch
(parameters, modulation, the wavetables it uses, step sequences, MSEGs): 35-160 KB, 50-210 KB as the base64 text the
engine's `"state"` key returns. SurgeXXL builds the wrapper with that buffer `CHUNK_MAX` bytes long (4 MB, from vst.json
`"defines"`) through `tools/wrap_chunk.py`, which changes only that line. The upstream change:

```diff
 #include "params.h"
+#ifndef CHUNK_MAX
+#define CHUNK_MAX 8192 /* the state chunk buffer's size (vst.json "defines"); an engine with a big state raises it */
+#endif
 ...
-    char chunk[8192];
+    char chunk[CHUNK_MAX];
```

plus a line in `tools/gen_vst.py`'s docstring (`defines`) and `docs/PORTING.md` ("State saved via chunks"). Every port
that doesn't set it builds exactly as before. Once it is in mpc-vst-plugins, `tools/wrap_chunk.py` passes the file
through unchanged (it checks for `CHUNK_MAX`) and can go.

Not verified on a device yet: how large a chunk MPC keeps in a project. JUCE stores it base64 in the project XML;
MPC OS's own instruments store kilobytes. SurgeXXL's first device test should save and reload a project with a
wavetable patch loaded.

## Large knobs drift because their film strip is declared one frame short

`tools/shadow_skin.py` gives a knob a strip of `FRAMES` (128) pictures and writes `numFrames` as `ROT_FRAMES = FRAMES - 1`. The MPC
takes a frame's height to be the picture's height divided by `numFrames` (the MPC plugin SDK's docs/ui-reference.md; its
`preview_ui.py` divides in whole pixels). For a frame of s pixels that is 128 s / 127, in whole pixels: s up to 126, and s + 1 from
127 up. So small knobs are right and large ones slide by a pixel for every step. That is what docs/NOTES.md has from the
device (2026-09-27: 126 px frames fine, 170 px ones drift), put down there to a 16384 px image limit. SurgeXXL's 130 px Pitch
knob was over the line. `tools/panel_art.py` writes the exact number here; upstream, `ROT_FRAMES = FRAMES` would do the same and
the size warning could go. Not yet confirmed on a device.

## MPE from the MPC

`tools/wrap_chunk.py` adds the plugin side of the MPC's MPE settings extension to `wrapper/vst2_wrap.c` (`effCanDo("mpcMPESettings")`
and `effVendorSpecific` `'MPEs'`, as the MPC plugin SDK's `framework/mpc_mpe.h` defines them). It works on the parameters by
their standard names, so any instrument on the wrapper that has them could use it.

## The echo of `audioMasterAutomate`

docs/NOTES.md (2026-10-08) has it from a device: MPC calls `setParameter` with the reported value from inside the plugin's
`audioMasterAutomate`. The wrapper takes that for a turn of the control and sets the engine again. That does no harm where an
engine holds just what its text says, but it does where the text is rounded or stands for something else: in Surge a
tempo-synced time, or a wavetable that belongs to the patch and has no number in the list. `tools/wrap_chunk.py` (`no_repeats`):

- `tell()` notes the parameter being reported and by which thread; `setParameter` returns at once for that parameter on that
  thread. (Comparing the values is not enough: the engine can have moved on between the report and the echo.)
- `set_param_now` leaves out `eng_set` when the parameter already reads as that value. Buttons are exempt (press and release
  both count).
- For parameters with `nudge_pct`: the same position twice in a row, not at either end, is one position and not one tick more. A
  host that plays automation sends values repeatedly, and the list walked away.

`test/echo_test.c` here imitates the echo on two instances and compares their chunks; it needs nothing of Surge but the names of
three parameters.

# For Surge XT

- **Samples that fill a wavetable.** `Wavetable::BuildWT` in 1.4.1 adds up to three silent frames to a sample and refuses the
  table when that makes more than `max_subtables` (512) frames. "Bowed String" of the shipped LinnStrument MPE patches has two
  samples of 512 frames: they are refused, and the patch plays some other wave. 1.3.4 loaded them. The fix here
  (`tools/surge-local.patch`, `Wavetable.cpp`) adds only as many silent frames as there is room for.
- **Airwindows on AArch64 Linux.** `long double` is 128 bits there and emulated in software: 71 of the 75 algorithms are many
  times slower than they need be. `double` is what it means on Windows, Apple silicon and 32-bit ARM. A Raspberry Pi has the
  same problem.
