# Changelog

## 0.5.1
Built and tested offline; the wheel is not yet tried on an MPC.
- **The MPC's wheel scrolls the BROWSE list touched last.** The wheel turns the `Data` handle of the component with the hardware focus,
  and a touch gives focus to a component that accepts it (MPC plugin SDK, docs/ui-reference.md 5.2). The rows were components of
  their own, most without focus and bound to their own switch. Now each list is one component bound to the list's knob
  (`panel.PANES`, `panel_art.panes`), its rows, page buttons and knob being parts of it with handles of their own; its Focus outline
  shows which one the wheel turns. Nothing else on the page accepts the focus. A push of the wheel in PATCHES presses LOAD.
- A wheel or Q-Link click on such a list reaches the engine as a step (`+`, `-`; `tools/wrap_chunk.py`), so that after a page
  turn, or with nothing chosen, it goes on from the page in view.
- No new parameters.

## 0.5.0
Built and tested offline; not yet tried on an MPC.
- **BROWSE page** (from PATCH, on the same function key): three lists of rows to tap, the collections (all, MPE, Exquis, LinnStrument,
  My patches, Factory, 35 authors), the folders of the chosen one, its patches by name (16 a page, all 3563 reachable). In "All
  patches" and "MPE patches" the folders are the last part of the folder's name over all authors, with four spellings put
  together (Bass, Ambiances, Vox, Vocals). A tap on a patch loads it at once (Auto Load off: LOAD does), also while another
  still loads; the last one counts. A Q-Link for each list. The page follows a patch chosen elsewhere; the state keeps what it
  shows (` BR `, after the settings).
- 44 new parameters at the end of the list (`br_coll`, `br_cat`, `br_patch`, their page buttons and rows). A row is
  mpc-vst-plugins' list row: a text, and a switch it answers as `<key>_on`. The wrapper (`tools/wrap_chunk.py`) lets the taps on
  these through and drops the MPC's echo of its own reports of them, as for every other control. An invisible button over
  each row takes the tap (MPC plugin SDK, "Buttons with captions").
- The lists are sorted once, when the plugin starts and after SAVE; choosing one goes over the patches' numbers only, as it happens
  under the audio thread's lock.
- PATCH page: the BROWSE button; the patch's name is a little smaller for it.

## 0.4.0
Surge XT 1.4.1 and the MPC plugin SDK 1.2. Built and tested offline; not yet tried on an MPC.
- **Engine and library: Surge XT 1.3.4 -> 1.4.1** (`third_party/surge`, `src/VENDORED.md`). 3563 patches (641 factory, 2922
  third-party; was 3008) and 931 wavetables (918 tables and 13 scripts; was 761). New filters MULTI Fast SVF and MULTI
  Xpander, new effect Floaty Delay. `tools/vendor_surge.sh` and `tools/surge-local.patch` now do the vendoring.
- **Left out: Convolution** (new in Surge 1.4): its work comes in bursts, 1.4-2.3 ms in the worst 128-frame block on a desktop
  computer against 0.3-1.1 ms without it, so an estimated 8-10 ms on an MPC whose block is 2.9 ms. Its impulse responses (42 MB)
  are not shipped. 3 patches use it, none in an MPE folder. Spring Reverb stays out (31 patches, 6 of them Exquis MPE ones).
  A slot of either type is off after a load.
- **PRESET menu: 860 entries** (was 700), fixed in `tools/presets.lock`: 0-699 as before, then 11 Exquis folders (135 patches),
  Luna's MPE patches (10) and two new factory patches. With them all 217 patches of Surge's MPE folders are in it.
  `tools/presets.py` appends what a newer library adds.
- **A patch from an MPE folder switches MPE on** when it is loaded, unless MPE's Param Lock is on. No patch switches it off.
- **MPE by the SDK** (docs/mpe.md): `"supportsMPE"` in plugin.json, the MPC's MPE settings extension (`mpcMPESettings`,
  effVendorSpecific `MPEs`, in `tools/wrap_chunk.py`), and the standard settings under their standard names: MPE Parameter Lock,
  Zone, Channels, Perf Param Lock, Press On, Slide On; plus Slide Range (Surge 1.4's unipolar timbre). Surge itself plays the
  Lower Zone only: the Upper Zone is mirrored, and channels outside the zone play without expression of their own. A
  controller's MPE Configuration Message (RPN 6) is followed. A page for all of it (MPE SETUP on PATCH), laid out as Akai's.
- **OPTIONS page** (from MOD): tempo sync, extended range, absolute, on / off and the mode (deform type, filter feedback type and
  so on) of the control moved last, or stepped to with `<` `>`.
- **Surge's FX presets (295) and LFO presets (128)** on FX and ENV / LFO.
- **Scripted wavetables** (`.wtscript`, Surge 1.4) are worked out by Surge's own generator thread when chosen.
- **PATCH page:** the browse list is ordered folder by folder (user, factory, third party), so `CAT` steps through the
  folders; it was one alphabet over all of them. New: MPE Patches Only, Hold Notes On Load (Surge 1.4).
- **Airwindows on the 64-bit MPCs:** the library's `long double` is 128 bits wide on AArch64 Linux and done in software. It is
  now `double`, as `long double` is on Windows, on Apple silicon and on 32-bit ARM. 686 patches use an algorithm that had it.
  Under qemu-aarch64 an 8-note chord of "Blade" (six such slots) went from 67.6 to 29.2 ms a block. All earlier 64-bit builds
  had this.
- **The MPC's echo:** MPC calls `setParameter` from inside `audioMasterAutomate` (mpc-vst-plugins' docs/NOTES.md, 2026-10-08), so
  after a patch load nearly every value came back. Setting it again rounded tempo-synced times, exchanged a patch's own
  wavetable for a library one and marked the patch as edited. Imitated offline: 412 of 3563 patches changed (124 lost their
  wavetable, 300 had other values changed), and no project kept a patch by its file name. The wrapper (`tools/wrap_chunk.py`)
  now drops the echo of its own report, sets only values the plugin does not have already, and takes the same position of a
  long list sent twice as one. 0.3.6 has the same path; not confirmed on a device.
- **Pads and a controller on the same track:** a pad's note on channel 1 brings no pressure, so (since 0.3.6) its velocity
  stands in, as channel 1's pressure. That is MPE's global pressure, added to every note, and it stayed on after the pad,
  through patch loads and PANIC. It now goes once the pad is let go and another channel plays, and with every "all notes off".
- **Skin:** a tile and a Track Edit icon (`tools/browser_art.py`), text and touch sizes by the SDK's guide, the names of a
  control's choices for the Q-Links and the data wheel (`replacementStrings`), two pages behind buttons (26 Q-Link tabs of
  the 32 the MPC takes). The knob film strips declared one frame less than they hold, so the MPC (as Akai documents
  it, and in Akai's previewer) drew the 130 px Pitch knob a pixel further off with every step; smaller knobs were right.
- **"Bowed String"** (LinnStrument MPE): Surge 1.4.1 refuses its two sample tables, because they fill a table to the last frame
  and leave no room for the silence it wants to add. They load without it, as in 1.3.4.
- **State:** the open option list, the control on the OPTIONS page and the MPE settings are saved. A library patch is kept by
  file name; the 30 files that Surge renamed or moved are found under their new names (`tools/patch_renames.tsv`). Projects of
  0.2.0-0.3.6 load unchanged. A state saved by 0.4.0 reads in 0.3.6 only as far as 0.3.6 knows it.
- **Parameters:** 39 appended (233 in all, 238 with the option lists), none moved or changed. The filter and FX type lists
  keep their old length for old automation; the pages use new parameters with the whole lists. The PATCH, WAVETABLE and PRESET
  parameters cover longer lists, so recorded automation of those three lands elsewhere.
- **What sounds different** (3008 patches rendered through both engines): about 60, 38 of them with the Phaser. Surge also
  ships new versions of 42 of the 63 LinnStrument patches and of 8 factory patches. An untouched library patch in a
  project opens in its new version; an edited one is stored whole.
- **Cost:** the same patches take 3 % more processor time than in 1.3.4 (671 patches, an 8-note chord, x86). The Exquis patches
  take about twice as much as the LinnStrument ones. Scaled by 6 (seven patches a Live III has measured: 3.7 to 8.7), an 8-note
  chord is over a block's time on 17 of the 135 Exquis patches and on 1 of the 63 LinnStrument ones; 4 notes on 2.
- `engine_test`: the MPE settings, all 217 MPE patches played as a controller and as a pad plays them, the options of every
  control, every FX and LFO preset, scripted wavetables, held notes across a load, the folder order, and a project saved by
  the released 0.3.6 (`test/fixtures`). `--only` and `--part` run parts of it.
- `test/echo_test.c` (new, in `run_tests.sh`): every PRESET entry loaded with and without the MPC's echo must save the same state.
- 32-bit build: Surge 1.4 takes the compiler's `std::filesystem`, which Zig's 32-bit library builds without 64-bit file numbers, so
  that no folder of a large drive could be read. It uses `ghc::filesystem` as 1.3.4 did (`tools/armv7-zig.cmake`).
- The SDK's `host_sim` passes; with some random seeds it flags the Wavetable Folder / Picture of an oscillator without a
  wavetable (a leftover table number that Surge does not save). Its `preview_ui.py` reports no warnings, its `validate.py` no
  errors and two warnings (controls smaller than 48 px, of 25 sizes; more than 256 MB of content).

## 0.3.6
Pads (notes with no pressure) on the MPE patches. Built and tested offline.
- With MPE on, a note-on on a channel that has had no channel pressure since its last note-on or note-off starts at a pressure
  equal to the velocity (`channelAftertouch`, so channel 1 also sets Surge's global aftertouch, as a real message would).
  Notes already sounding on the channel keep the louder value. A note with its own pressure (the LinnStrument sends 0
  first) is untouched; with MPE off nothing is added.
- `engine_test`: all 63 LinnStrument MPE patches play a pad note at least half as loud as with pressure (34 did not before);
  a note with its own pressure 0 stays quiet; MPE off adds nothing.

## 0.3.5
The first save after a project loads, found on the first Live III run. Built and tested offline.
- The fingerprint that tells whether the kept state text is current no longer includes the `deactivated` flag, which Surge
  recalculates for FX parameters on the first audio block after a load. Patches that came back from a project looked
  edited and paid a full save (9.5 ms on the device) at the first autosave.
- `engine_test`: 46 untouched library patches save as references after a second of audio (46 of 46), and 30 edited
  patches restored from a state and played a second save again from the kept text (30 of 30); hooks for the fingerprint's
  parts and the parameter diff are kept for tests.
- `mpc_bench`: `--probe-delay` (default 1 s) keeps state calls off the chord's first blocks; `--edited` makes every state
  call a full save; default length 4 s.
- First Live III measurements in the README: 4.7% to 35.8% of a block per instance for an 8-note chord (median 17%).
- Not changed: a full save of an edited patch is still about 9.5 ms on the device.

## 0.3.4
Hanging notes after the MPC's glitch: recovery, and the means to find the cause. Built and tested offline.
- The wrapper passes `effMainsChanged`, `effStartProcess` and `effStopProcess` to the engine (`host_mains`). A resume
  that follows a suspend lets go of every held note; a resume with no suspend before it does nothing.
- The engine keeps which keys it believes are held, and `surgexxl.log` records: the host's suspend / resume / start /
  stop (`host:`); gaps of more than 50 ms between audio blocks (`audio:`), at most 60 lines; keys held at every save;
  and a note-on for a key still held, with how long it has been held (`midi:`), at most 40 lines.
- PANIC and a patch load forget the held keys.
- `engine_test`: held keys counted, a resume after a suspend releasing them, a resume without a suspend not, a
  retriggered key released by one note-off.
- Not claimed: that this is the cause. An overflow of the MPC's own MIDI input queue would not be repaired by it.


## 0.3.3
A lighter project save (the MPC's autosave), and a benchmark. Built and tested offline.
- **The state is a file reference for an untouched library patch**: `SXXL1 ... @patches_factory/Leads/X.fxp ...`, about
  90 bytes and no saveRaw, instead of about 45,000 bytes of text. A restore loads the file as LOAD does. A reference
  also carries the FX bypass setting, which Surge keeps across loads (new `GL` item at the end of the state).
- **The patch part of the last state is kept** and handed out again while nothing has changed: no `set()` of a key
  that can change the patch, no load, and the same fingerprint of every parameter value, wavetable queue and macro.
  A restored state seeds it. An edited patch is still saved in full.
- Measured in the emulator: a save was 13.6 ms, 11.7 ms of it Surge's saveRaw and 1.9 ms turning it into text, so a
  smaller text would not have helped; a repeat save is 0.2 ms, a reference 0.4 ms.
- `surgexxl.log` records every save: its size, how it was made (`library file`, `saveRaw` or `kept`) and its time.
- `tools/bench/mpc_bench.cpp`: a small host to run on the MPC over SSH that times the audio blocks per patch and the
  block held up by a state call.
- `engine_test`: reference states, every kind of edit saved and restored exactly, 26 random edits, the speed of a
  repeated save, and the audio-thread cost of the wrapper's readout polling (0.04 ms per 100 ms).
- Older states load unchanged; a state saved by 0.3.3 as a reference or with the new item reads in 0.3.2 only as far as
  the patch (0.3.2 cannot read a reference).


## 0.3.2
More presets, and no LOAD press. Built and tested offline.
- **700 VST programs** (was 76): the 76 of 0.3.1 keep their positions (projects saved with it keep their entry),
  then Surge's factory folders but Templates and Tutorials, each a heading and its patches (609 patches). The
  LinnStrument MPE headings read `== MPE: <folder> ==`.
- **Auto Load** (new `autoload` parameter, on by default, saved in the state, on the PATCH page beside SAVE and on
  Q-Link page PATCH 3): a patch chosen with `<`, `>`, `CAT` or the PATCH knob loads once the choice has been
  unchanged for 0.3 s. LOAD still works.
- One parameter appended (`autoload`): earlier projects load unchanged.
- `engine_test`: the list's length and its first entries, and Auto Load.
- Not done: real MPC preset files (`.xpl`) for folders and favorites; it needs a look at how the MPC stores presets
  on a device first.

## 0.3.1
The LinnStrument MPE patches in MPC's PRESET menu. Built and tested offline; not yet tried on an MPC.
- **76 VST programs** (vst.json `"programs"`, the new `preset` parameter): entry 0 is the PATCH page's own sound, then
  each of Surge's 12 LinnStrument MPE folders as a heading followed by its patches (63). Picking a patch loads it as
  LOAD does; entry 0 and the headings do nothing.
- The entry is in the state, so MPC re-selecting the saved program when a project loads does not reload the factory
  patch over the restored sound. A patch loaded from the PATCH page that is not in the menu shows entry 0.
- One parameter appended (`preset`): 0.2.0 and 0.3.0 projects load unchanged.
- `engine_test`: the menu's length against the parameter's range, its order, a heading, the first and last patches,
  the entry across a state restore, a PATCH page load.
- 0.3.0's MPE had its first device test: per-note bends and polyphonic aftertouch came through on an MPC Live III
  with a LinnStrument (Surge's LinnStrument MPE "Bell Piano"), with some audio glitches.

## 0.3.0
MPE. Built and tested offline; not yet confirmed on an MPC.
- **MPE switch and MPE Bend Range** (1-96 semitones, 48 by default) on the PATCH page and Q-Link page PATCH 3. With
  MPE on, each note's pitch bend, pressure and timbre (CC 74) reach its own voice through Surge's MPE voice handling;
  channel 1 is the global channel. Both settings are the instance's: saved in the project, kept across patch loads.
  A controller that announces its bend range (RPN 0) sets it.
- **The plugin's own MIDI port, "SurgeXXL MIDI In"** (ALSA sequencer, `src/alsa_seq.h`). MPC hands a plugin on a
  track every note-on on channel 1, so MPE cannot arrive through the track; a MIDI track whose output port is this
  one, output channel Any, keeps each event's channel. Once the port has delivered anything the track's own MIDI is
  ignored. The technique, its evidence and the port code are from the mpc-mpe project
  (https://github.com/uncertainblume/mpc-mpe, MIT).
- **MPE status line** on the PATCH page: the port, and the channels note-ons have arrived on by port and by track.
- The plugin answers yes to the host's "MPE" capability question.
- Saving the project while a patch is loading now waits for the load instead of saving no state (found by the
  SDK's `host_sim`).
- Three parameters appended (`mpe`, `mpe_bend`, `mpe_status`): 0.2.0 projects load unchanged, with MPE off.
- `engine_test` measures per-note bend (two ranges, both directions), another channel's bend, the global channel,
  per-note pressure, polyphonic aftertouch, per-note timbre, MPE off, and the setting across a patch load and a
  state restore.
- Next: confirming all of this on a device, then Surge's patches in the MPC's preset list with their folders.

## 0.2.0 (SDK package, `sdk-v0.2.0`)
- **64-bit MPCs (MPC Live III, MPC XL) and MPC OS 3.10.1's External Plugin Support**: `./build.sh --sdk` builds the
  plugin folder of Akai's MPC plugin SDK (`plugin.json`, `VST/surgexxl-arm32.so` and `-arm64.so`, `Plugin Skins/`,
  `Content/`) for a drive's `VST2 Plugins` folder. The user folder is then `SurgeXXL` at the root of that drive.
- Fixed for aarch64: LuaJIT's interpreter was assembled for big-endian bytecode (the vendored CMake never told DynASM
  the byte order), so a formula modulator with a branch crashed. Found by `engine_test` under qemu-aarch64.
- The library is linked `-z nodelete`: a host that unloads the plugin no longer leaves Surge's exit-time destructors
  and the crash log's signal handlers pointing at unmapped code (a crash at exit in the SDK's `host_sim`).
- The crash log names pc, lr and sp on aarch64 too. `test/run_tests.sh arm64`.


## 0.2.0 (the Force, upstream)
- **Fixed: SurgeXXL loaded nothing (or took MPC down when a track switched to it) on every Force.** MPC's service runs
  with no `HOME` variable, and Surge's start-up asked for the home folder before anything else, so no instance could
  ever be made: the crash log said `create: exception The environment variable HOME is unset or empty`. Surge now never
  looks there (the plugin has its own user folder, `/sdcard/SurgeXXL`). Every offline test (x86, and the Force binary
  under an ARM emulator) now runs with no HOME as MPC does; the old code fails it with the Force's exact log line.
- Built with mpc-vst-plugins at sunskiefer 3845bea: the Q-Link / automation UpdateDisplay fix (#486-#489) and the
  installer's escaped L'Cronx name.
- The whole library stays in (every factory and third-party patch and wavetable). The package is big (about 450 MB
  unpacked): install it on its own, not in a batch with other plugins (see the release notes).

## 0.1.3
- Packed under **L'Cronx**: the plugin folder is now `L'Cronx - VST - SurgeXXL` and MPC lists the maker as L'Cronx. Nothing else
  changed from 0.1.2. If you installed 0.1.2, run its `uninstall.sh` first (copy out anything you saved inside the plugin
  folder), then install 0.1.3. The installer handles the ' in the folder name.

## 0.1.2
- Q-Links in the order of your SurgeXXL Q-Link Map (qlinks.json): MIXER's mute, solo and route rows on their own
  Q-Link pages with Ring 1x2 / 2x3 included, FILTER's types and subtypes beside their filter, the envelope shapes on
  ENV / LFO 4, FX On and Type first on FX, the patch browser off PATCH's Q-Links (touch only).
- Still crashing on LOAD on a Force after 0.1.1, so this version brings its own crash log: `/sdcard/SurgeXXL/surgexxl.log`
  gets a line per instance, LOAD (and how long it took) and state restore, and, if MPC is about to go down, the
  signal, where in the plugin it happened and the plugin's return addresses on the stack. The library keeps its symbol
  table (no debug info) so those addresses name functions.
- Hardening around LOAD: the load thread has an 8 MB stack and its own signal stack; no exception can leave the
  plugin (each entry point and the load catch, log and carry on).

## 0.1.1
- Fixed: LOAD crashed the Force ("Your Force recovered from an internal error"). Surge loads a patch on its own
  thread, and while it ran MPC read every value and value text again (the LOAD press refreshes the pages), played
  notes and moved Q-Links into the half-loaded patch. The plugin now loads on its own thread and nothing else touches
  the synth until it is done: the sound is silent for the moment of the load, the pages keep their last values and
  show "Loading...", and notes and Q-Link moves in that moment are dropped. A new offline test does what MPC does
  during a load (reads every page, plays notes, moves Q-Links) and runs clean under ThreadSanitizer (the old code:
  322 races).

## 0.1.0
- Surge XT 1.3.4's engine (the Surge Synth Team) as an MPC OS VST2 instrument for the Force, built headless for its
  32-bit ARM (Cortex-A17, NEON) with zig; Spring Reverb left out (a patch using it loads with that slot off), MTS-ESP off, Lua formula modulators interpreted (no JIT).
- Eight pages in InterzoneXXL's look (Valley sliders and Rogan knobs, VCV switches) with LXRXXL BAZZLINE's mixer
  faders and lit keys: OSC, MIXER, FILTER, ENV / LFO, STEP SEQ, MOD, FX, PATCH. Pages follow the edited scene and the
  selected oscillator, LFO and FX slot; oscillator and FX parameter names change with the type (Surge's own names).
- Every factory and third-party patch (3008) and wavetable (761); a picture of each shipped wavetable; your own
  patches (SAVE as SurgeXXL NNN) and wavetables (RESCAN) in /sdcard/SurgeXXL, first in the lists.
- Modulation: browse the scene's routings, pick a source, LEARN a target by touching any control, depth, clear.
- The 8 macros with the patch's names; polyphony limit 2-32; RMXXXL's brickwall limiter on the output (-0.3 dBFS).
- The whole sound in the MPC project (Surge's patch, every LFO's steps, the page selections), through mpc-vst-plugins'
  wrapper with a 4 MB state chunk (tools/wrap_chunk.py, offered upstream: docs/UPSTREAM.md).
- Q-Links: 8 knobs per Q-Link page, from qlinks.json (the SurgeXXL Q-Link Map's format, as BAZZLINE's).
- Offline tests: the engine (patches, FX types, wavetables, save, state, learn) and mpc-vst-plugins' host test, on x86
  and as the Force build under qemu-arm. Found and fixed offline: a 32-bit build without 64-bit file offsets lists no
  folders on filesystems with large inode numbers.
