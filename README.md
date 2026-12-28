# SurgeXXL for the MPC plugin SDK

![SurgeXXL, its pages](docs/img/pages.png)

**Surge XT, the Surge Synth Team's open-source hybrid synthesizer, as an instrument plugin for Akai MPC standalone
hardware, packaged the official way: for MPC OS 3.10.1's External Plugin Support, built to Akai's
[MPC plugin SDK](https://github.com/inmusic-software/mpc-plugin-builder-sdk).**

*Dedicated to Roger Linn and Geert Bevin, creators of MPE and the Linnstrument, and to Wendy Carlos, the pioneer without
whom none of this would be possible.*

This is a fork of [SurgeXXL](https://github.com/sunskiefer/SurgeXXL) by **L'Cronx**, who did the real work: they
put Surge XT 1.3.4's sound engine on the Akai Force, drew its eight pages, mapped every control to the Q-Links and
wrote the tools and tests around it. Everything that makes this an instrument is theirs. This fork changes how it is
built and packaged, adds a 64-bit build and MPE, and since 0.4.0 runs Surge XT 1.4.1.

## Why this fork exists

Two reasons.

**To make SurgeXXL SDK compliant.** With MPC OS 3.10.1, Akai opened the MPC to third-party plugins: a
`VST2 Plugins` folder on any drive, a switch in Preferences, and a public SDK that describes the plugin folder
format. The original SurgeXXL predates that. It was made for the Force and installed through the community
[mpc-vst-plugins](https://github.com/sd88me/mpc-vst-plugins) loader. The goal here was to take the same instrument
and deliver it through the new open route Akai provides: no installer script, no changed system files, one folder
you copy to a drive, and a build for the 64-bit MPCs (MPC Live III, MPC XL) as well as the 32-bit ones.

**To play MPE on the MPC.** Surge ships a set of patches written for the LinnStrument, and Surge's engine has MPE
voice handling built in. Those patches are wonderful in Surge on a computer, and I wanted them, played with
per-note slides and pressure, on an MPC, perhaps as my main LinnStrument synth. Version 0.3.0 added what that needs, and
0.4.0 does it the way Akai's SDK now describes and puts every MPE patch Surge has in the MPC's own preset list; see
[MPE](#mpe) for what is there and what is still unproven.



If anyone finds any of this this super useful and can afford it, send me a tip on PayPal, I'm hilariously unemployed: <img width="500" height="500" alt="paypalqrcode" src="https://github.com/user-attachments/assets/f481d192-200a-4d61-a5a7-09f00cb26175" />


## Status

> [!WARNING]
> **Experimental. Not fully tested, and it may have major usability problems.** Treat this as an early test build,
> not a finished instrument.
>
> - It has had very little use on real hardware: one MPC Live III, briefly. Nearly all the checks behind it ran
>   offline, under an emulator.
> - Third-party plugins have no crash protection on the MPC. A fault in the plugin can take the MPC down and lose
>   unsaved work. **Save your project before you load it**, and do not use it in a session you cannot afford to lose.
> - The pages and Q-Link layout were designed for the Akai Force. How well they work on other MPCs is not known.
> - Some things are awkward or missing; see [Known problems](#known-problems).
> - **No warranty, no liability.** See [Disclaimer](#disclaimer).

Both libraries pass the project's own tests under an emulator, and the package passes the SDK's validator (see
[Testing](#testing)). Please report what you find under Issues.

| | |
|---|---|
| Runs on | MPC OS **3.10.1 or later**. 64-bit: MPC Live III, MPC XL. 32-bit: MPC X, X SE, Live, Live II, One, One+, Key 61, Key 37, Force |
| Package | `L'Cronx - VST - SurgeXXL/`, about 525 MB unpacked (Surge's whole patch and wavetable library is inside) |
| Engine | Surge XT 1.4.1 with 3563 patches and 931 wavetables (up to 0.3.6: Surge XT 1.3.4) |
| Tested on a device | **0.5.0 and its BROWSE page: reported to work on an MPC. 0.5.1: not yet.** Before them: 0.3.0 loaded and played with MPE on one MPC Live III; the original 0.2.0 on an Akai Force (firmware 3.9.1, community loader) |

## Known problems

- **No search, and no favorites.** Since 0.5.0 the BROWSE page has every patch in its folder, but you cannot type a name, and
  presets in the MPC's own list (819 of the 3563) cannot be starred as favorites; see [Presets](#presets).
- **MPE has had one first test on hardware**, with 0.3.0, and it worked there: per-note bends and polyphonic aftertouch
  came through on an MPC Live III with a LinnStrument. Audio glitches were heard, and nothing else about it has been
  checked on a device. How the MPC sets a plugin's MPE up by itself (new in 0.4.0) is built to Akai's description and
  tested against Akai's own test program, not on an MPC. See [MPE](#mpe).
- **Tested on almost no hardware.** Voice counts and CPU load on each MPC model are unmeasured.
- **A large package.** About 525 MB on the drive, and it can be slow to copy and to scan.
- **Two of Surge's effects are not in it.** Convolution (new in Surge 1.4) costs more than an MPC can spare, and Spring
  Reverb was left out before; see [0.4.0](#040-surge-xt-141-and-every-mpe-patch-in-the-mpcs-list). A patch that uses one
  loads with that effect off: 34 of the 3563.
- **Audio glitches.** The first MPE test heard some, and a brief glitch has been seen around the MPC's autosave. The
  cause has not been found; 0.3.3 removes one suspect (the cost of a save) and adds the tools to look at the rest
  (the benchmark, and the log that 0.3.4 extends).
- **Hanging notes.** After the glitch around the MPC's autosave, a note can keep sounding until the same key is hit
  again (the PATCH page's PANIC also clears it). 0.3.4 lets go of held notes when the MPC resumes the plugin and logs
  what happens; the cause is not known, and it may be the MPC's own MIDI input dropping a note-off, which the plugin
  cannot repair. See [0.3.4](#034-hanging-notes).

If you hit something else, it is probably not you. Open an Issue.

## Install

1. Download `surgexxl-<version>-mpc-sdk.zip` from [Releases](../../releases) and unzip it.
2. **If you have an older version: delete its folder first** (`L'Cronx - VST - SurgeXXL` inside `VST2 Plugins`). Copying
   over it would leave some patches behind that have a new name now, and they would show up twice. Your own patches are
   not in that folder; see below.
3. Copy the folder `L'Cronx - VST - SurgeXXL` into a folder named exactly `VST2 Plugins` at the root of a USB
   drive, an SD card or the MPC's internal drive.
4. On the MPC: **Preferences > Enhancements (Beta)**, turn on **Enable Enhancements** and **External Plugin Support**.
5. Restart the MPC (it keeps the pictures of an older version until then). SurgeXXL is in the plugin browser under
   **External Plugins**.

Over the network instead, with the SDK's own tool (the MPC needs developer mode on; the SDK's
`docs/install-and-test.md` explains it):

```
python3 tools/mpc_remote.py <mpc ip address> add surgexxl-<version>-mpc-sdk.zip
```

Your own patches and wavetables live in a `SurgeXXL` folder at the root of the same drive, beside `VST2 Plugins`.
Updating or removing the plugin never touches it.

## What this fork changed

Eleven versions so far. **0.2.0** (`sdk-v0.2.0`) is the original instrument, repackaged for the SDK with a 64-bit
build and two crash fixes, and nothing else. **0.3.0** adds MPE. **0.3.1** puts the LinnStrument MPE patches in the
MPC's preset list. **0.3.2** puts Surge's factory patches there too and adds Auto Load. **0.3.3** makes the project save much lighter
(the MPC's autosave) and adds a benchmark to run on the MPC. **0.3.4** tries to recover from hanging notes and logs
what the MPC does to the plugin, so that the cause can be found. **0.3.5** fixes the first save after a project loads
(measured on a Live III) and improves the benchmark. **0.3.6** makes notes that come without pressure (the MPC's pads) audible on the MPE patches. **0.4.0** moves
to Surge XT 1.4.1 and to version 1.2 of Akai's SDK. **0.5.0** adds a page to browse the patches by folder,
and **0.5.1** lets the MPC's wheel scroll its lists.

### 0.5.1: the wheel on the BROWSE page

Built and tested offline; the wheel itself is not yet tried on an MPC.

**Touch a list and the MPC's big wheel scrolls it**: collections, folders or patches, one entry a click. An orange outline shows
which list has the wheel. Anywhere in the list counts as a touch, its `<` `>` and its knob too. In PATCHES the patch loads as soon as
you stop turning for about a third of a second (with Auto Load on); with it off, push the wheel in, or press LOAD. After you turn a page with `<` or `>`,
the wheel goes on from the page you see. LOAD and AUTO LOAD leave the wheel with the list it was on.

### 0.5.0: BROWSE, the patches by folder

![The BROWSE page](docs/img/browse.png)

Press **BROWSE** on the PATCH page (or press the PATCH tab again until it shows). Three lists stand side by side, and you tap
your way from left to right:

1. **COLLECTION**: all patches, all MPE patches, the Exquis and the LinnStrument ones, your own (**My patches**, what SAVE keeps and
   what you put in `SurgeXXL/Patches`), Surge's factory patches, and each of the 35 other authors.
2. **FOLDER**: the folders of that collection. In *All patches* and *MPE patches* these are the kinds of sound over all authors:
   every bass, every pad, every lead.
3. **PATCHES**: what is in the folder, by name, 16 at a time. **Tap one and it loads.** With **Auto Load** off, a tap only
   chooses it and LOAD loads it. Tapping the lit one again brings back the patch as it was made.

`<` and `>` under a list turn its pages. The knob under each list (Q-Links 1, 2 and 3) goes through it one by one, so you can
stay in a folder and turn through its patches while you play. All 3563 patches are there. The page follows a patch chosen
elsewhere, and a project remembers where you were.

The MPC's own preset list is as it was.

### 0.4.0: Surge XT 1.4.1, and every MPE patch in the MPC's list

Built and tested offline; not yet tried on an MPC.

1. **Surge XT 1.4.1 instead of 1.3.4.** 3563 patches (3008 before) and 931 wavetables (761 before), two new filters (MULTI
   Fast SVF and MULTI Xpander), a new effect (Floaty Delay), and more than two years of Surge's own fixes. Thirteen of the wavetables
   are scripts that Surge works out when you pick them; that takes a moment.
2. **Every MPE patch Surge comes with is in the MPC's preset list: 217.** New are the 135 made for the Exquis and 10 by
   Luna, beside the 63 for the LinnStrument and the factory's 9. The list now has 819 patches. Its first 700 entries stay
   where they were, so a project keeps the one it had.
3. **Picking an MPE patch switches MPE on.** You no longer have to do that by hand. If you want MPE to stay as it is, turn
   on **Param Lock** beside the switch.
4. **MPE as Akai's SDK 1.2 describes it.** The plugin tells the MPC that it plays MPE, so the MPC shows its MPE badge and
   sets the plugin's MPE up from the track's own settings when you add it to a track. **MPE SETUP** on the PATCH page
   opens a page with the same settings, names and layout as the MPC's own MPE synths: zone, number of channels, bend range,
   Press, Slide and the two locks. See [MPE](#mpe).
5. **OPTIONS**, a page behind a button on MOD: what Surge's own window has in its right-click menus, for the control you
   moved last. Tempo sync, extended range, absolute, on / off, and the control's modes (the LFO's deform types, the filter
   feedback types and so on).
6. **Surge's effect and LFO presets**: 295 for the effects, on the FX page, and 128 for the LFOs, on ENV / LFO. These
   include Surge's formula and MSEG shapes, which could not be reached before except through a patch.
7. **Easier stepping on the PATCH page.** `CAT` now goes from folder to folder. (Until now the list was one alphabet over all
   folders, so `CAT` went to the next patch in most cases.) **MPE PATCHES ONLY** makes the buttons and the knob stop at MPE
   patches only. **HELD NOTES STAY ON LOAD** carries the notes you hold over into the next patch.
8. **A tile and an icon** for the MPC's Sounds mode and Track Edit button. Text is at least as large as Akai's SDK asks for,
   and buttons are larger where a page had room for it. Q-Links and the data wheel now show the names of a control's
   choices.
9. **Faster on the 64-bit MPCs** (Live III, XL). Surge's Airwindows effects worked in a number format that those processors do
   not have, so every step of the sum was done in software. They now use the processor's own format, the one Surge uses
   on Windows and on current Macs. Every 64-bit version before this one had the fault. 686 of the patches use such an
   effect, among them 106 of the 135 Exquis patches; under the emulator the heaviest of them takes less than half the time.
10. **A patch stays as Surge made it.** By the notes of the framework this plugin is built on, the MPC sends every value that a
    plugin reports straight back to it. A patch that loads changes nearly every control, so nearly every value came back,
    and some did not survive that: tempo-synced times were rounded to another note value, and a patch's own wavetable
    was exchanged for one of the library. Imitated offline, this changed 412 of the 3563 patches (124 of them lost their
    own wavetable), 9 of the MPE patches among them, and it made a project store each patch whole instead of by its
    name. The plugin now ignores what is only its own report coming back. The earlier versions worked the same way, so
    they most likely had this fault on an MPC too.
11. **Mended on the way:** after a note from a pad, everything a LinnStrument played on that track was pressed harder than
    it should be (the pad's velocity stayed on as pressure under every note; since 0.3.6); the picture of the large Pitch
    knob slid out of its place as it turned; "Bowed String", one of the LinnStrument patches, plays with its own sample
    tables (Surge 1.4.1 itself refuses them); the browser and list controls that Akai's simulator used to flag now read
    back and save as they should.
12. **Left out: Surge's new Convolution effect.** Measured, it does its work in bursts: an estimated 8 to 10 ms on an MPC,
    where a block of audio has 2.9 ms, which would be heard as dropouts. Three patches use it, none of them an MPE patch.
    Spring Reverb stays out as before: 31 patches use it, 6 of them for the Exquis. Those patches load with that one
    effect off.

**The new patches ask for more.** For the same 8-note chord, an Exquis patch takes about twice the processor time of a
LinnStrument patch. That was measured on a desktop computer; set beside what a Live III measured with an earlier version
(see [Benchmark](#benchmark)), it gives a rough estimate for that MPC:

| One instance, share of the audio time | LinnStrument patches | Exquis patches |
|---|---|---|
| 8 notes at once, typical | about a quarter | about half |
| 8 notes at once, more than there is | 1 of 63 (Hammered Strings) | 17 of 135 |
| 4 notes at once, more than there is | none | 2 (Blade, Cold Arrival) |

The 17, heaviest first: Blade, Orion, Elements, Brutus, Cold Arrival, Ophicle, Eyes Of The Tiger, Dreaming Blades, Precision
Bass, Woaaaa, Physy Contrabass, Dub, Strynth, Whales, Pulp, Bongo Rub and Ficelle. The step from one machine to the other
was between 4 and 9 for the patches that both measured (6 is used here), so take it as a hint and not as a limit. If a
patch crackles, turn **Poly Limit** down on the PATCH page; notes that are still fading out count too. The old patches cost
what they did: 3 in 100 more, measured over the 671 in the old preset list.

**What sounds different.** Surge's authors have changed some patches: 42 of the 63 LinnStrument patches are new files, and
at least 20 of those have new settings (Miles Trumpet, Dark Crystal Flute, Stratus Clean, Theremin and others). A project
that holds one of Surge's patches just as it came opens the new version of it; a patch you had edited is saved whole and
stays as it was. Beyond that, about 60 of the 3008 old patches sound clearly different in the new engine, many of them
patches that use the Phaser effect. That was measured by playing all 3008 through both; none of the 60 is a LinnStrument
patch.

**What may need a look in an old project.** Recorded automation of three controls means something else now, because their
lists are longer: the PATCH, TABLE and PRESET knobs. Everything else is kept: a project saved with 0.3.6 opens with all its
values, and the 30 patches that Surge has renamed or moved are found under their new names.

### 0.3.6: pads on the MPE patches

On a Live III, playing the MPC's pads into a SurgeXXL track set to an MPE patch gave the right notes at a nearly
inaudible level. Surge's MPE patches take their loudness from each note's **pressure**, which a LinnStrument sends just
before every note and the pads never send. Measured offline across all 63 LinnStrument MPE patches: 34 were less than
half as loud for a note with no pressure, several near silent (Erhu and the Talking Synths 0.000, Miles Trumpet 0.003
against 0.275 with pressure).

1. **With MPE on, a note that arrives with no pressure now starts at a pressure equal to its velocity**, as a channel
   pressure message on its channel would set it (so a hard pad hit is loud, a soft one is soft). If notes are already
   sounding on that channel, the louder value is kept. The bridge in the mpc-mpe project does the same (its Z Start).
2. **A note that brings its own pressure is untouched**: a LinnStrument sends pressure 0 just before a note-on and that
   stays 0. **With MPE off nothing is added**, because pressure is then one global aftertouch shared by every note.
3. **Tests:** every one of the 63 patches plays a pad note at least half as loud as the same note with pressure (before the
   change 34 did not, and one patch, Sad Subway Horn, still failed with a first version that did not set Surge's global
   aftertouch on channel 1, which is where pads arrive); a note with its own pressure 0 stays quiet; MPE off adds nothing.
4. **What this does not answer:** why pads reach a SurgeXXL track set to take MIDI from the bridge only. The plugin never
   sees which port the MPC took the MIDI from; it plays what the MPC gives it on its track, or what is written to its own
   "SurgeXXL MIDI In" port. The status line on the PATCH page shows which of the two the notes came by. See
   [MPE](#mpe).

### 0.3.5: the first save after a project loads

The first device run of 0.3.3/0.3.4 (a Live III) showed that a save of a patch restored from a project cost 9.5 ms, about
three audio blocks, where the saves of untouched library patches cost 0.1 to 0.2 ms. The offline tests found why.

1. **Surge recalculates a flag on some FX parameters (`deactivated`) on the first audio block after a load**, with
   nobody touching anything. The fingerprint that decides whether the saved text is still current included it, so those
   patches looked edited a moment after loading and paid a full save once. It is no longer part of the fingerprint.
2. **Tests that would have caught it:** 46 untouched library patches spread over the whole library each load, play for
   a second, and must save as a file reference (46 of 46; before the fix one failed). 30 edited patches each have their
   state restored into a second instance (a project reload), play a second, and the next save must hand the same text
   back without a full save (30 of 30; before the fix two paid again, Brass Nostalgia and Garage Depth).
3. **A full save of an edited patch is still about 9.5 ms on the device**, once per edit and per instance (the saved text
   is then kept). Nothing here shortens that. Doing that work without holding up the audio would mean running Surge's
   save while the audio runs, as Surge's own plugin does; it is not done because a mistake would be a crash, not a click.
4. **The benchmark** now keeps its state calls off the chord's first blocks (`--probe-delay`, default 1 second), so that
   a state call is no longer blamed for the heavy note-on blocks, and has `--edited`, which changes a parameter before
   every state call so that each one is the full save of an edited patch. Both were suggested by the first device run.

### 0.3.4: hanging notes

A note that keeps sounding after a glitch, until you hit the same key again, has lost its note-off somewhere between
the controller and Surge. This version does not claim to know where.

1. **A resume after a suspend lets go of every held note.** If the MPC stops the plugin around a project save and
   starts it again, a note-off sent in between cannot arrive, so the plugin releases what is held, as plugin
   frameworks do on a resume. A first start with no suspend before it does nothing, so held notes are not cut when
   a project loads or a transport starts (if the MPC does either through the same call, `surgexxl.log` will say so).
2. **`surgexxl.log` now says what happened.** It records the MPC suspending, resuming, starting and stopping the
   plugin; every gap of more than 50 ms between audio blocks, with the number of keys held; the number of keys held
   at every save; and any note-on for a key that is still held, which proves that its note-off never arrived.
3. **The PANIC button** on the PATCH page releases everything now, as before; it is the quickest way out of a hung
   note until the cause is known.

What is not known, and what the log will show after the next glitch and hang:
- whether the MPC stops and restarts the plugin around an autosave (the `host:` lines);
- whether the audio really stops for a time (the `audio:` lines give the length);
- whether the note-off was lost on the way in (a `midi:` line when the key is played again).

One possibility the plugin cannot repair: if the MPC's own MIDI input queue overflows while the audio is stopped, which a
dense MPE stream could do, notes-off are dropped before the plugin sees them. The `midi:` line would then appear with
no `host:` line before it.

### 0.3.3: a lighter save, and a way to measure

1. **What the plugin hands the MPC when it saves a project is now small and quick for an untouched patch.** When
   a patch from Surge's own library has been loaded and not edited, the saved state is the patch's file name (about
   90 bytes) instead of the whole patch (about 45,000 bytes of text). Restoring it loads that file, as LOAD does. A
   patch you have edited is saved in full, as before, and the saved text is then kept and handed out again while
   nothing changes, so an autosave of a patch you are only playing costs almost nothing.
2. **Why this and not just a smaller state:** in the emulator, 11.7 ms of a 13.6 ms save was Surge writing out
   the patch, and 1.9 ms was turning it into text. A smaller text does not shorten the wait; skipping the writing does.
   Compressing it would have added time, so it is not done.
3. **It must never save a stale sound.** The saved text is rebuilt whenever anything that can change a patch is
   touched, and a fingerprint of every parameter value catches what MIDI or Surge itself can change. The test saves
   after each kind of edit (a parameter, an option, a switch, a step, a macro, the FX type and its parameters, the
   wavetable, a modulation) and after 26 random edits, restores each into a second instance, and requires every
   value to match. A save that is a file reference also keeps the FX bypass setting, which Surge carries across
   patch loads and a file cannot.
4. **The plugin writes what each save cost to `surgexxl.log`** (in the `SurgeXXL` folder at the root of the drive):
   `state: 90 bytes of text (library file) in 0.4 ms`, `... (saveRaw) in 12 ms`, or `(kept)`. After the next
   autosave it shows what the save really costs on your MPC.
5. **`tools/bench/mpc_bench.cpp`**, a small program to run on the MPC over SSH, measures how much of the audio
   budget each patch uses and how long a block is held up by a save. See [Benchmark](#benchmark).
6. Tests: the reference form, every edit above, the random edits, and the speed of a repeated save.

What this does not do: it does not prove that autosave is what makes the audio glitch (that is still to be seen on
the device), and it does nothing for Surge's own CPU use, which the benchmark is for.

### 0.3.2: more presets, and no LOAD press

1. **The MPC's preset list grows from 76 to 700 entries**: the 76 of 0.3.1 stay exactly where they were (so projects
   saved with 0.3.1 keep their entry), followed by Surge's 15 factory folders (Basses, Brass, Chords, FX, Keys,
   Leads, MPE, Pads, Percussion, Plucks, Polysynths, Sequences, Splits, Vocoder, Winds), each a heading followed by
   its patches: 609 more patches. Surge's Templates and Tutorials folders are left out; they are starting points
   and lessons, not sounds. The LinnStrument MPE headings now read `== MPE: Basses ==` and so on, to tell them from
   the factory folders.
2. **Auto Load** on the PATCH page (a lit switch beside SAVE, and on Q-Link page PATCH 3): with it on, a patch you
   choose with `<`, `>`, `CAT` or the PATCH knob loads by itself once you stop changing the choice for about
   0.3 seconds, so there is no LOAD press, and stepping quickly through the list does not load every stop. It is on
   by default. Switch it off if you would rather load by hand: an auto load replaces the sound on the track, and any
   edits to it, exactly as LOAD does.
3. One parameter was added at the end of the list (`autoload`); projects from earlier versions load unchanged.
4. Tests: the list's length, its first entries, and Auto Load (not loading early, restarting its wait on a new
   choice, loading the settled choice, doing nothing when off).

**Why "popular" patches are not the criterion:** Surge keeps no record of which patches are popular, so there is
nothing in it to rank by. Its factory set is the Surge team's own curated collection, which is why it was chosen.

### 0.3.1: the LinnStrument MPE patches as MPC presets

1. The plugin now offers **76 programs** to the MPC, which lists them in its own preset selector: a first entry for
   the PATCH page's own sound, then Surge's 12 LinnStrument MPE folders, each as a heading (`== Basses ==`) followed
   by its patches, 63 in all.
2. Picking a patch there loads it, exactly as LOAD on the PATCH page does. The headings and the first entry do
   nothing.
3. The chosen entry is saved in the project with the sound, so reopening a project does not reload the factory
   patch over your edits.
4. One parameter was added at the end of the list (`preset`); projects made with 0.2.0 and 0.3.0 still load.
5. Tests: the list's length and order, a heading doing nothing, the first and last patches loading and playing, the
   entry kept in the project state, and the wrapper's own program checks.

Details: [Presets](#presets). Not yet tried on an MPC.

### 0.3.0: MPE

1. An **MPE switch** and an **MPE Bend Range** control on the PATCH page, on Q-Link page PATCH 3, saved in the
   project. Three parameters were added at the end of the list, so projects made with 0.2.0 still load.
2. **The plugin's own MIDI port**, "SurgeXXL MIDI In", so that each note keeps its channel. The technique and the
   port code come from [mpc-mpe](https://github.com/uncertainblume/mpc-mpe).
3. A **status line** that shows the port and the channels arriving by each route.
4. The plugin answers yes to the MPC's "MPE" capability question.
5. **Tests**: per-note bend at two bend ranges, up and down; a bend on another channel leaving the note alone;
   the global channel; per-note pressure; polyphonic aftertouch; per-note timbre; MPE off; the setting kept across a
   patch load and restored from the project state. All pass on the 64-bit build under an emulator.

Details and set-up: [MPE](#mpe).

### What comes next

- **0.4.0 on a real MPC**, with the LinnStrument, and tracking down the audio glitches heard in the first test.
- **Preset files for the MPC's own browser** (folders, and favorites), which SDK 1.2 now describes. See
  [Presets](#presets) for why this version still has a built-in list.

### 0.2.0: the SDK package

- **The SDK plugin folder.** `./build.sh --sdk` builds `plugin.json`, `version.xml`, `VST/surgexxl-arm32.so`,
  `VST/surgexxl-arm64.so`, `Plugin Skins/` and Surge's data as `Content/`, as the SDK's
  `docs/plugin-folder-format.md` describes. It passes the SDK's `tools/validate.py`.
- **A 64-bit build.** Surge's engine for aarch64 with NEON, tuned for the Cortex-A55 baseline the SDK names. The
  original built 32-bit ARM only.
- **A crash fixed on 64-bit.** Surge's formula modulators run on LuaJIT. The build never told LuaJIT's code
  generator the byte order, so on aarch64 the interpreter read its own bytecode wrongly and crashed at the first
  branch. The original project's own test found it under an emulator.
- **A crash fixed at unload.** A host that unloaded the plugin left Surge's exit-time clean-up pointing at code that
  was no longer there. The library now stays loaded.
- **The user folder moved** to the root of the drive for the SDK layout, outside the plugin folder that an update
  replaces.
- The crash log names registers on aarch64; `test/run_tests.sh arm64` runs the tests on the 64-bit build.

The Force build through the community loader (`./build.sh` with no option) is still there and unchanged in what it
produces.

## MPE

In since 0.3.0, and since 0.4.0 the way Akai's SDK describes it. **One test on a device so far, with 0.3.0:** on an MPC
Live III with a LinnStrument played **straight into the plugin track**, Surge's LinnStrument MPE "Bell Piano" took per-note
bends and polyphonic aftertouch. That is one device, one controller and one sitting, with some audio glitches; everything
else below is tested offline only.

### Setting it up with a LinnStrument

1. **On the LinnStrument** hold the **ChPerNote** button (Per-Split Settings, MIDI Mode): that sets the firmware's MPE setup in
   one go. By hand it is: MIDI Mode **ChPerNote**, Main channel 1, Per-Note channels 2 and up, Bend Range **48**, Timbre/Y
   **CC 74**, Loudness/Z **Channel Pressure** (Poly Pressure also works).
2. **On the MPC** add a **plugin track** with SurgeXXL and set the track's MIDI input to the LinnStrument, Input Channel
   **All**. If your MPC OS has MPE settings for the track, turn them on before you add the plugin: the MPC then sets the plugin
   up to match.
3. **Pick a patch** below one of the `== MPE: ... ==` or `== Exquis: ... ==` headings in the MPC's preset list. That switches
   MPE on by itself.
4. **Play, and read the line at the bottom left of the PATCH page.** `Notes from the track: ch 2-8` (or however many
   channels you play) is right. `ch 1` only means that the MPC gives the plugin every note on one channel: check Input
   Channel **All**, and if it stays that way use [the port](#if-every-note-bends-together-the-port).

To hear only what MPE does, switch on **MPE PATCHES ONLY** on the PATCH page: `<`, `>`, `CAT` and the knob then stop at the
217 MPE patches and nowhere else.

### The settings

The **PATCH** page has the switch, the bend range and **MPE SETUP**, which opens the rest:

| Setting | What it does |
|---|---|
| MPE On | Off / On. A patch from an MPE folder switches it on; no patch switches it off |
| Zone, Channels | Which channels carry the notes. **Lower Zone** (the LinnStrument's): channel 1 for what goes for all notes, a note each on 2 and up. **Upper Zone**: 16, and 15 down. Up to 15 note channels |
| Bend Range | How far a note's own bend goes, 1 to 96 semitones. 48 is the MPE standard and the LinnStrument's |
| Press, Slide | Off: the plugin does not listen to the notes' pressure, or to CC 74 (the LinnStrument's Y axis) |
| Slide moves | **Up and down** around the middle, as Surge has always had it, or **up only** from the bottom (new in Surge 1.4) |
| Param Lock | One for each half of the page. On: a patch, a preset or a project does not change that half. The MPC switches it on when it sets MPE up itself |

All of it is saved with the MPC project.

- With MPE on, each note's **pitch bend** (slides), **pressure** and **slide** reach that note's voice and no other, through
  Surge's own MPE voices. **Polyphonic aftertouch** reaches the key it was sent for, with MPE on or off. A bend on the
  zone's own channel moves every note, by the scene's Bend Up / Down.
- If the controller announces its bend range or its zone (the LinnStrument does the first), the plugin follows it and shows
  it, unless Param Lock is on.
- **The MPC's pads** send no pressure, and many MPE patches take their loudness from it. A note that comes without pressure
  starts at a pressure equal to its velocity ([0.3.6](#036-pads-on-the-mpe-patches)).

### If every note bends together: the port

Older MPC software hands a plugin on a track every note on channel 1, whatever channel it was played on, and then MPE through
the track cannot work. For that case the plugin opens **a MIDI port of its own, "SurgeXXL MIDI In"**, at operating-system
level; the MPC lists it beside the hardware ports, and what is sent to it keeps its channels. This comes from the
[mpc-mpe](https://github.com/uncertainblume/mpc-mpe) project, whose
[docs/research.md](https://github.com/uncertainblume/mpc-mpe/blob/main/docs/research.md) has the evidence and the
measurements; the port code here (`src/alsa_seq.h`) is that project's.

1. Preferences > MIDI / Sync > Input Ports, the LinnStrument's row: **Track** on, **Global** off.
2. Add a **plugin track** with SurgeXXL and pick an MPE patch.
3. Add a **MIDI track**: MIDI Input Port the LinnStrument, Input Channel **All**; MIDI Output Port **SurgeXXL MIDI
   In**, Output Channel **Any**; Monitor **Auto** (or Merge); record-arm it.
4. Play. The line on the PATCH page now names the port and its channels. Record on the MIDI track: every event is stored with
   its channel and plays back as played.

Once the port has delivered anything, SurgeXXL ignores MIDI from its own track (so nothing plays twice) until you press
PANIC or load the plugin again. mpc-mpe's
[routing guide](https://github.com/uncertainblume/mpc-mpe/blob/main/docs/routing-guide.md) has more recipes and a
troubleshooting table.

### What is not known yet

- How any of this behaves on an MPC other than the one Live III, and on the 32-bit models at all.
- What the MPC sends when it sets the plugin's MPE up itself. The plugin answers as Akai's document says and passes the check
  in Akai's own test program; nobody has seen the two meet on a device.
- Whether recording and playing back an MPE take behaves the same as playing live.
- Where the audio glitches heard in the first test come from.
- The port is an operating-system feature that Akai's SDK neither documents nor forbids. A later MPC OS could stop
  listing such ports. MIDI through it is timed to the audio block: about 3 ms at the default 128 frames.

## Presets

The MPC shows a plugin's built-in programs in its own preset selector. SurgeXXL offers 819 patches there, grouped by folder:

```
- Patch page -
== MPE: Basses ==              the LinnStrument patches (63), 12 folders
Bass Guitar
...
== Basses ==                   Surge's factory patches (609), 15 folders
...
== Exquis: Basses ==           new in 0.4.0: the Exquis patches (135), 11 folders
...
== MPE: Luna ==                new in 0.4.0: Luna's (10)
...
== New in factory ==           new in 0.4.0: two more factory patches
...
```

- Pick a patch and it loads. If it is an MPE patch, MPE goes on.
- `- Patch page -` means "whatever the PATCH page loaded". It is what the list shows after you load some other
  patch from the PATCH page, and picking it does nothing.
- The headings only group the list; picking one does nothing.
- New patches are at the end, not sorted in, because a project remembers its preset by its place in the list.
- Names are cut at 23 characters, the plugin format's limit, so "Vintage Demonic Brass Ensemble" reads
  "Vintage Demonic Brass E".
- The other 2,744 patches (Surge's third-party collections, its templates and tutorials) are on the BROWSE page, which has
  every patch in its folder (see [0.5.0](#050-browse-the-patches-by-folder)).

### Why the MPC's list has no real folders, and no favorites

- **A plugin can only hand the MPC one flat, numbered list of program names.** The folders you see on the MPC's own
  instruments belong to Akai's own preset system. The headings are the nearest thing to folders that a flat list
  allows.
- **Favorites are for files.** The MPC's favorites work on items in its browser, which are files. A program in a
  plugin's own list is not a file, so there is nothing to mark; to reach one you load the plugin, then choose the
  program. This is the explanation that fits what the SDK documents and what you see on the device; it has not been
  confirmed by testing on a device.
- **There is a route to real folders now, and it is not taken yet.** Version 1.2 of Akai's SDK describes preset files
  (`.xpl`), which the MPC shows in folders and which, being files, could be favorites. But it says a plugin may have either a
  built-in list or preset files, **never both**, so the files would replace the list above. The list has been used on
  a device and a project remembers its place in it, so this version keeps it, and has its folders on the BROWSE page.
- **The 1024 limit is not the MPC's.** It is a cap in the wrapper this plugin is built on. The list of 860 (patches and
  headings) is within it. Whether the MPC's selector scrolls a list that long comfortably is something to find out on a
  device.

## Benchmark

`tools/bench/mpc_bench.cpp` loads the plugin the way the MPC does and times every audio block, so that the
glitches can be traced to something. For each patch it plays an 8-note chord for three seconds and reports the
average, 99th-percentile and worst block time as a percentage of the 2.9 ms a block has, and how many blocks ran
over. A second thread asks for the plugin's state four times a second while it plays (what autosave does) and the
report gives the longest state call and the longest block that overlapped one.

Build it on a Linux computer (it needs the Zig toolchain the build already uses), copy it to the MPC and run it
there with the MPC otherwise quiet, since it shares the CPU with the MPC application:

```
tools/zig64/zcxx -std=c++17 -O2 -o mpc_bench tools/bench/mpc_bench.cpp -ldl -lpthread
scp mpc_bench root@<mpc ip>:/tmp/
ssh root@<mpc ip> "/tmp/mpc_bench '/nvme/VST2 Plugins/L'\''Cronx - VST - SurgeXXL/VST/surgexxl-arm64.so' --every 25"
```

The "state ms" figure is the whole call as the host sees it, so it includes any wait for the audio block that is
running at the time to finish; the plugin's own log (`surgexxl.log`) gives the time of the work itself.

`--edited` changes a parameter before every state call so that each call is a full save of an edited patch; `--probe-delay S`
(default 1) keeps the state calls away from the chord's first blocks.

`--every N` tries every Nth program, `--programs 2,50,300` picks them, `--notes` changes the chord size, `--seconds`
the length. It writes nothing but its report and opens no audio device. Run on the MPC, the figures say what one
instance costs; two instances cost about twice as much, and so on.

### First measurements on a Live III (0.3.4, MPC app running a project)

25 patches (every 25th program), an 8-note chord for 3 seconds each:

- Average cost: **4.7% to 35.8% of a block per instance, median 17%**. The heaviest were DX Electric Piano (36%), Choir
  Pad Thing (34%), Pad 1 (28%) and Synth Choir MW O-Ah (27%); the lightest FM Bass 5, Koala 2 and Probability (about 5%).
- 99th-percentile block: at most 57% (Pluck And Sing). **One block in the whole run took longer than its budget** (110%,
  Pluck And Sing), at the start of the chord. Blocks that start a chord are the worst: eight notes starting at once cost
  70 to 90% of a block in several patches, where played notes one or two at a time cost much less.
- So one instance is comfortable on this unit, and two or three should be, if the other tracks leave room; chords that
  start a lot of voices at once are what can run over. These figures include the MPC application's own load.

## About this fork, and how it was made

I am not a coder. This is vibe coded to the max: I describe what I want and an AI writes all of it. This port was
made with [Claude](https://claude.com/claude-code), Anthropic's AI model,
working in the repository: Claude read the original project and Akai's SDK, wrote the build changes, found and
fixed the two crashes above, and ran the tests. I chose the goal and the direction, and the testing on real hardware falls to me.

I will do my best to work with Claude on changes and updates when they seem necessary. If something is broken, open
an Issue and say which MPC and which MPC OS version you have and what you did; the crash log (below) helps a great
deal. Please be patient, and please do not take problems with this fork to L'Cronx or the Surge Synth Team: they
did not make this package.

## Disclaimer

This software is provided **as is, with no warranty of any kind**, and you use it **entirely at your own risk**.
It is experimental, written by an AI at the direction of someone who cannot review the code, and barely tested on
real hardware. It runs inside the MPC's own application with no crash protection.

To the fullest extent the law allows, nobody involved in this fork accepts any liability for anything that
happens as a result of using it: crashes, freezes, lost or corrupted projects, lost work, lost time, a ruined
session or performance, damage to equipment or hearing, or anything else. That holds for the original authors of
SurgeXXL, Surge XT and the libraries too, none of whom made this package. Sections 15 and 16 of the GNU General
Public License, version 3 (`LICENSE`), which cover exactly this, apply in full.

Back up your projects. Keep the volume down the first time you load it. Do not rely on it on stage.

This is an unofficial community project. It is not made, tested, supported or endorsed by Akai Professional,
inMusic, the Surge Synth Team, L'Cronx or Roger Linn Design. Using third-party plugins is at your own risk as far
as Akai is concerned too: read the warning the MPC shows when you turn External Plugin Support on.

## Thanks

- **[mpc-mpe](https://github.com/uncertainblume/mpc-mpe)**, the earlier project in which the way to get MPE into
  an MPC plugin was researched and built (also with Claude): the finding that a plugin's own MIDI port keeps its
  channels, the port code used here, and the routing recipes. It in turn rests on what the community measured in
  [mpc-vst-plugins](https://github.com/sd88me/mpc-vst-plugins) and on the LinnStrument's open-source firmware.

- **L'Cronx**, for [SurgeXXL](https://github.com/sunskiefer/SurgeXXL). This fork is a repackaging of their
  instrument.
- **The Surge Synth Team** and every contributor to Surge XT, and Claes Johanson, who wrote Surge and gave it away.
- **Akai Professional and inMusic**, for opening the MPC to third-party plugins and publishing the SDK.
- **sd88me** and the mpc-vst-plugins contributors, whose wrapper and skin builder this plugin is built on.
- **Roger Linn and Geert Bevin**, creators of MPE and the Linnstrument, and **Wendy Carlos**, the pioneer without
  whom none of this would be possible. This is dedicated to the three of them.

---

# The instrument

What follows is L'Cronx's documentation of SurgeXXL, kept as written apart from the places this fork changed
(folders, building, testing). The Q-Link layout and the tested voice counts were made for the Force's eight knobs.

## What's in it

- **Surge XT 1.4.1's engine**: 2 scenes, 3 oscillators each (Classic, Sine, Wavetable, S&H Noise, Audio In, FM3,
  FM2, Window, Modern, String, Twist, Alias), 2 filters per voice in 8 configurations with all of Surge's filter types,
  the waveshaper, Amp and Filter EG, 6 voice and 6 scene LFOs (Step Seq, MSEG, Formula and the rest), the modulation
  matrix, 16 FX slots (every Surge effect but Spring Reverb and Convolution), the 8 macros; MIDI notes and velocity, pitch bend, channel and poly pressure, MPE, mod wheel and the other CCs, sustain.
- **All the patches and wavetables**: Surge's factory and third-party collections, browsed folder by folder; and its presets
  for effects and LFOs.
- **Your own**: SAVE writes the sound as `SurgeXXL 001`, `002`... into `/sdcard/SurgeXXL/Patches/SurgeXXL`;
  wavetables (`.wt` or `.wav`) you copy into `/sdcard/SurgeXXL/Wavetables` appear in the list (RESCAN while the
  plugin is open). Your files come first in both lists.
- **Pictures of the wavetables**: the OSC page draws the selected table (each of the 918 shipped tables has a picture; the
  13 that a script works out have none).
- **Every page on Q-Links**, 8 knobs per Q-Link page, in an order you can change with the SurgeXXL Q-Link Map.
- **Left out**: Spring Reverb (Surge's own build flags it as not working on 32-bit Linux) and Convolution (too heavy for an
  MPC, see 0.4.0). The 31 and 3 patches that use them load with that slot off. Airwindows (Surge's effect with 75 Airwindows
  algorithms inside) is in: 714 patches use it. MTS-ESP microtuning is off (it needs a host-wide library); Scala tunings in
  patches work.

## The pages

MPC shows eight tabs; three more pages open from a button (OPTIONS on MOD, BROWSE and MPE SETUP on PATCH). Most pages show **the edited scene** (A or B: the SCENE buttons on MOD and PATCH, Surge's own
"Active Scene") and, where there are several, **the selected** oscillator, LFO or FX slot: pick one and every control
shows that one.

| Page | Controls |
|---|---|
| OSC | OSC 1/2/3, TYPE (12), the type's seven parameters (sliders, named for the type), Keytrack, Retrigger, Pitch, Octave; the wavetable: its name, folder and picture, `<` `>` (one table), `FOLDER` (the folder before / after), RESCAN, TABLE (a Q-Link through the list) |
| MIXER | Osc 1-3, Ring 1x2, Ring 2x3, Noise: level (fader, value in the window), MUTE, SOLO, ROUTE (F1 / BOTH / F2); Pre-Filter gain; FM routing and depth, Noise Color, Osc Drift; the scene's Volume, Pan, Width |
| FILTER | Filter configuration (8), waveshaper type and drive; Filter 1 and 2: type (all of Surge 1.4's), subtype, cutoff, resonance, FEG amount, keytrack; Feedback, Balance, Highpass; Link Resonance, Filter 2 Offset Mode |
| ENV / LFO | Amp EG and Filter EG: A, D, S, R, Digital / Analog, the three shapes; LFO 1-3 and S-LFO 1-3 (Surge's voice LFOs 1-3 and scene LFOs 1-3): shape, rate, phase, amplitude, deform, trigger, unipolar, and its envelope (delay, attack, hold, decay, sustain, release); Surge's LFO presets (`FOLDER`, `<` `>`) |
| STEP SEQ | The selected LFO's 16 steps (bipolar), loop start and end. The LFO plays them when its shape is Step Seq |
| MOD | The scene's modulation routings: ROUTING (turn through them; past the last one: NEW), SOURCE, TARGET (LEARN, then touch or turn any control on any page), DEPTH, CLEAR; OPTIONS opens the next page |
| OPTIONS | Surge's right-click menus, for the control you moved last on any page (`<` `>` step through all that have options): four switches (tempo sync, extended range, absolute, on / off, named as Surge names them for that control) and its MODE (deform type, filter feedback type and so on) |
| FX | The 16 slots (A and B inserts, sends, globals 1-4); the selected slot's type, its twelve parameters (named for the type), On; Surge's presets for that type (`<` `>`); the scene's four send levels and the four returns; FX Chain bypass |
| PATCH | BROWSE; stepping (`<` `>`, `CAT` for the folder before / after, PATCH on a Q-Link), LOAD, SAVE, Auto Load, the loaded patch's name; the 8 macros with the patch's own names; MPE (Off / On), its Bend Range, MPE SETUP, MPE PATCHES ONLY, HELD NOTES STAY ON LOAD and the MPE status line; Scene A/B, Scene Mode, Play Mode, Poly Limit, Portamento, Bend Up / Down, Split Point, Volume, PANIC. The MPC's own preset selector lists the MPE and factory patches |
| BROWSE | Opened by BROWSE on PATCH: collections, folders and patches as three lists to tap, or to scroll with the wheel; LOAD, Auto Load |
| MPE | Opened by MPE SETUP: MPE On, Zone, Channels, Bend Range, Press, Slide, how Slide moves, and the two Param Locks; see [MPE](#mpe) |

The other six voice LFOs and scene LFOs (Surge's 4-6) still run as the patches use them; the pages show 1-3 of each
because the Force's own automation covers the rest. MSEG and Formula LFOs play as the patch or the LFO preset made them
(their curves and scripts are not edited here).

## Folders

**SDK package (this fork):** Surge's data is the plugin folder's `Content/`, and your files are in `SurgeXXL` at the
root of the drive that holds `VST2 Plugins` (`Patches/`, `Wavetables/` and the crash log `surgexxl.log`). Where the
text below says `/sdcard/SurgeXXL`, read that folder.

**Force package (community loader):** the plugin finds its data next to its library (`<plugin folder>/data`: Surge's patches, wavetables, presets,
tunings) and keeps your files in a `SurgeXXL` folder beside the `Synths` folder it is installed in:
`/sdcard/SurgeXXL` for `/sdcard/Synths`, `/media/<card>/SurgeXXL` on a card. It makes `Patches/` and
`Wavetables/` there the first time it runs. Reinstalling or updating the plugin never touches it.

## Crash log

`/sdcard/SurgeXXL/surgexxl.log` (next to your Patches and Wavetables) records each instance, each LOAD and project
restore, and, if the plugin brings MPC down, where it happened. Attach it to an Issue.

## The project, presets and state

The whole sound is saved with the MPC project: every parameter, the modulation, the wavetables, the step sequences
and MSEGs (Surge's own patch format), plus what the pages are showing. It is larger than most plugins' state
(50-210 KB of text); see docs/UPSTREAM.md.

## CPU

SurgeXXL runs at MPC's 44.1 kHz with Surge's own 2x oversampled oscillators, on the Force's Cortex-A17 with NEON (the
build targets it). The polyphony limit is 2-32 (Surge's default 16; half of Surge's 64). A patch with many unison
voices costs more per note. The first device test measures it (mpc-vst-plugins `tools/bench.sh`).

## Q-Links

Each page's controls are on its Q-Link pages, 8 knobs each (the Force's eight knobs), in the order of `qlinks.json`.
Change the order with the **SurgeXXL Q-Link Map** (number the controls on a picture of each page, save
`surgexxl-qlinks.json`), then build with it as `qlinks.json`. Triggers (LOAD, SAVE, PANIC, LEARN...) are touch only.

## Building

On x86-64 Linux (the build runs small Linux helper programs, so not on macOS or Windows directly):

```
git clone --recursive https://github.com/uncertainblume/SurgeXXL && cd SurgeXXL
pip install ziglang Pillow cairosvg       # plus cmake, ninja and a host gcc
./build.sh --sdk                          # -> build/sdk/L'Cronx - VST - SurgeXXL/   (MPC OS 3.10.1+, the SDK folder)
./build.sh                                # -> build/package/L'Cronx - VST - SurgeXXL/   (the Force, community loader)
```
No Docker. The **SDK release** workflow (`.github/workflows/sdk-release.yml`) does the `--sdk` build on GitHub and
publishes the zip. `SXXL_WT_PICTURES=0 ./build.sh` builds without the wavetable pictures (a lighter skin).

### For MPC OS 3.10.1+ (External Plugin Support, every MPC)

`./build.sh --sdk` builds the plugin folder of Akai's [MPC plugin SDK](https://github.com/inmusic-software/mpc-plugin-builder-sdk)
(version 1.2) instead: `build/sdk/L'Cronx - VST - SurgeXXL/` with `plugin.json`, `VST/surgexxl-arm32.so` (MPC X, Live, One, Key,
Force) and `VST/surgexxl-arm64.so` (MPC Live III, MPC XL), `Plugin Skins/` and Surge's data as `Content/`.
`SDK_ARCHS=arm64 ./build.sh --sdk` builds one of them only. Copy the folder into `VST2 Plugins` at the root of a
drive, or install it with the SDK's `tools/mpc_remote.py <ip> add "build/sdk/L'Cronx - VST - SurgeXXL"`; on the MPC,
Preferences > Enhancements (Beta): Enable Enhancements and External Plugin Support. Your files are then in `SurgeXXL` at the
root of that drive (beside `VST2 Plugins`). The 64-bit build is Surge's engine as it is for aarch64 (NEON, tuned for
the Cortex-A55 the SDK names).
To move to a newer Surge XT, see `src/VENDORED.md`.
Releases: mpc-vst-plugins' `tools/release.py` (docs/RELEASING.md there), license `GPL-3.0-or-later`.

## Testing

`test/run_tests.sh [x86|arm|arm64|all] [--patches all|N]`:
- `test/engine_test.cpp`: every parameter answers; continuous and option round trips; every Nth patch (or all) loads
  and plays a chord with bounded output, counting the patches that had a removed FX; every FX type plays; the
  wavetables (picture numbers, a user wavetable added and rescanned, the scripted ones); SAVE; the state restored on a second
  instance; LEARN; the OPTIONS of every control; every effect and LFO preset. On x86 and, under qemu, as the 32-bit and the
  64-bit build.
- MPE, in the same test: on a sine patch, the pitch of a held note is measured while per-note bend, pressure, polyphonic
  aftertouch and slide are sent on its own channel and on another one, with MPE on and off, in both zones and with each
  switch and lock. **All 217 MPE patches** are played as a LinnStrument plays them and as a pad does, and none may be silent.
  The MIDI port itself cannot be tested offline (the emulator has no ALSA sequencer); it is the mpc-mpe code, which that
  project tests against the ALSA headers.
- Old projects: `test/fixtures` holds a project saved by the released 0.3.6 itself, and every value in it must come back.
- mpc-vst-plugins' `tools/host_test.c` on the whole plugin (wrapper and engine): names, set/get, option stepping by
  wheel and Q-Link, the long lists' stepping, popups, note to audio, MPC's STOP quirk, the chunk, CC Q-Links, two threads.
- `test/echo_test.c`: every entry of the MPC's preset list is loaded into two instances, and one of them gets each value it
  reports sent straight back, as an MPC does it. Both must save the same state.
- The SDK package: the SDK's `tools/validate.py` on the folder (0 errors, 2 warnings: the smaller buttons and the
  rows of the option lists are under the 48 pixels it recommends for a finger, and the library is over 256 MB), and its
  `tools/host-sim` on the plugin, which plays the MPC's part: loading, playing, presets, state, a random sweep of every
  parameter, and the MPC's MPE messages. With 30 of 60 random seeds it passes outright (0.5.0: 31 of 60). What it flags in
  the others, none of it heard:
  - The Wavetable Folder and Picture of an oscillator that uses no wavetable: Surge leaves the number of the last one there
    and does not save it.
  - The place in the patch lists after a reload, only where the test pressed SAVE in between: the list is another one then,
    and the plugin shows the loaded patch instead (15 of the 18 runs with a SAVE, none of the 42 without).
  - A random value that happens to land next to the current one of a list: it counts as one click of the wheel.
- The skin: `./build.sh --skin-only`, then the SDK's `tools/preview_ui.py`, which also reports text that is too small or too
  long, controls that are too small to touch, and controls that cover each other (no warnings; the pages above are its
  output).

## Credits and licences

- **SurgeXXL** (the plugin layer, the pages, the tools): L'Cronx, GPL-3.0-or-later
  ([sunskiefer/SurgeXXL](https://github.com/sunskiefer/SurgeXXL)).
- **This fork** (the SDK packaging, the 64-bit build and its fixes, MPE): made with Claude, under the same licence,
  GPL-3.0-or-later (`LICENSE`).
- **The MIDI port** (`src/alsa_seq.h`): from [mpc-mpe](https://github.com/uncertainblume/mpc-mpe), MIT licence
  (in the file's header and `src/VENDORED.md`).
- **Surge XT**: the Surge Synth Team and contributors, originally by Claes Johanson (Vember Audio), GPL-3.0-or-later
  (`third_party/surge`, see `src/VENDORED.md`), with its libraries under their own licences: the sst libraries
  (GPL-3.0, MIT), LuaJIT (MIT), Airwindows (MIT), SIMDe (MIT), fmt (MIT), PEGTL (MIT), Mutable Instruments' eurorack code
  (MIT), r8brain-free-src (MIT), pffft (BSD-like), tuning-library (MIT), binn (Apache-2.0), zstd (BSD) and sqlite (public
  domain). The factory and third-party patches and wavetables are Surge's,
  by their authors, distributed with Surge under its licence.
- **Artwork**: Valley Audio's sliders and Rogan knobs (ValleyRackFree, GPL-3.0-or-later; the Rogan knobs are Valley's
  recolouring of VCV's Component Library, CC BY-NC 4.0), VCV's CKSS switch (CC BY-NC 4.0), as in InterzoneXXL;
  LXRXXL BAZZLINE's fader box, cap and lit key by Suns Kiefer; Titillium Web (SIL OFL 1.1).
  Because of the CC BY-NC 4.0 graphics, SurgeXXL is free and must not be sold.
- **mpc-vst-plugins** (the VST2 wrapper, the skin builder): sd88me and contributors.

SurgeXXL is not affiliated with or endorsed by the Surge Synth Team, Akai Professional or inMusic. This fork is not
affiliated with or endorsed by L'Cronx, Roger Linn Design, or anyone thanked above.
