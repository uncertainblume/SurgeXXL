SurgeXXL 0.5.1 for MPC OS 3.10.1 or later: **the MPC's wheel scrolls the lists of the BROWSE page.** With Surge XT 1.4.1.

**Experimental. Built and tested offline; the wheel is not yet tried on an MPC. No warranty and no liability: you use it at your own risk.**
A plugin fault can take the MPC down, so save and back up your project before loading it. See the README's warning, Known
problems and Disclaimer.

## What is new in 0.5.1

On the BROWSE page, **touch a list and the MPC's big wheel scrolls it**, one entry a click: collections, folders or patches. An orange
outline shows which list has the wheel. In PATCHES the patch loads when you stop turning; with Auto Load off, push the wheel in
or press LOAD. Projects made with 0.5.0 load as they were.

## From 0.5.0

**BROWSE**, the orange button on the PATCH page, opens three lists side by side: tap a **collection** (All patches, MPE patches,
Exquis, LinnStrument, My patches, Factory, or one of 35 authors), then a **folder** (Basses, Pads, Leads ...), then a
**patch**, and it loads. All 3563 patches are there. The knob under each list is on Q-Links 1 to 3, so you can stay in a folder and
turn through its patches while you play.

## From 0.4.0

If you come from 0.3.6 or older, this is new too:

1. **Surge XT 1.4.1** instead of 1.3.4: 3563 patches (3008 before), 931 wavetables (761 before), two new filters and the
   Floaty Delay effect.
2. **All 217 MPE patches in the MPC's preset list.** New are 135 made for the Exquis and 10 by Luna. Picking one switches MPE on.
3. **MPE the way Akai's SDK 1.2 describes it:** the MPC can set the plugin's MPE up itself, and **MPE SETUP** on the PATCH page
   has zone, channels, bend range, Press, Slide and the Param Locks.
4. **OPTIONS** (from the MOD page): tempo sync, extended range, deform types and Surge's other right-click options for the
   control you moved last.
5. **Surge's own presets for effects (295) and LFOs (128)**, on the FX and ENV / LFO pages.
6. **`CAT` steps through the folders**, **MPE PATCHES ONLY** keeps browsing to the MPE patches, and **HELD NOTES STAY ON LOAD**
   carries held notes into the next patch.
7. **Faster on the 64-bit MPCs** (Live III, XL): 686 patches used effects that worked in a number format those processors do
   not have. Every earlier 64-bit version had this fault.
8. **A patch stays as Surge made it.** An MPC sends every value a plugin reports straight back to it, and some did not survive
   that: imitated offline, 412 patches lost their own wavetable or had other settings changed. The earlier versions most likely
   had this fault on an MPC too.
9. **Pads and a controller on one track:** in 0.3.6 a pad's velocity stayed on afterwards as extra pressure under every note of
   the controller. It no longer does.

## Good to know

- **Left out:** Surge's new Convolution effect (too heavy for an MPC; 3 patches use it) and, as before, Spring Reverb (31 patches).
  Those patches load with that one effect off.
- The Exquis patches ask for about twice the processor time of the LinnStrument ones. By a rough estimate, 17 of the 135 are too
  much for a Live III with eight notes at once (the README names them), two of them with four. If a patch crackles, turn
  **Poly Limit** down on the PATCH page.
- Projects made with earlier versions load. A project with one of Surge's patches just as it came opens Surge's new version of
  it, and some of those have changed. Recorded automation of the PATCH, TABLE and PRESET knobs lands elsewhere, because
  those lists are longer.

## Install

**If you have an older version, delete its folder first** (`L'Cronx - VST - SurgeXXL` in `VST2 Plugins`); your own patches are
not in it. Unzip, copy the folder `L'Cronx - VST - SurgeXXL` into `VST2 Plugins` on a drive, turn on Preferences >
Enhancements (Beta) > Enable Enhancements and External Plugin Support, restart the MPC. About 525 MB unpacked.

MPE in SurgeXXL builds on the mpc-mpe project: https://github.com/uncertainblume/mpc-mpe
SurgeXXL is by L'Cronx (https://github.com/sunskiefer/SurgeXXL). Surge XT is by the Surge Synth Team.
GPL-3.0-or-later; free, not to be sold.
