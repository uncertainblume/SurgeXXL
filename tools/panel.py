#!/usr/bin/env python3
"""SurgeXXL's pages: where every control sits on MPC's plugin screen (1280 x 628), and how it looks.

    python3 tools/panel.py --write     (writes layout.conf from this file and qlinks.json)
    python3 tools/panel.py --check     (fails when layout.conf is stale)

The look is InterzoneXXL's (Valley's sliders and Rogan knobs, VCV's switches, white section frames with their titles in
a white tab, Titillium Web lettering on #282828), with LXRXXL BAZZLINE's mixer faders and lit keys, as in the page
mockups. layout.conf only carries the tabs, one framework widget per control (so mpc-vst-plugins builds the skin's
skeleton: tabs, Q-Links, popups, readouts) and the Q-Links; tools/panel_art.py then draws every page and control from
the descriptions here. Coordinates are page pixels (x 0..1280, y 0..628); layout.conf's are Force Shadow pixels
(y + 86).

Q-Links come from qlinks.json, the file the SurgeXXL Q-Link Map saves (format "qlink-map 1", as BAZZLINE's): per page,
knob n = Q-Link page (n-1)//8 + 1, knob (n-1)%8 + 1. A page missing from it gets the default order (DEFAULT_QLINKS).

The MPC has eight function keys, one per page. Three more pages share a key with another one (SUB_OF): BROWSE and MPE with
PATCH, OPTIONS with MOD, as Akai's own MPE pages do (MPC plugin SDK, docs/ui-guide.md): a button on the page opens them (goto),
as does pressing the key again, and their BACK button returns. The newer pages follow the SDK's sizes (docs/ui-design.md):
touch targets of at least 48 px, lettering from 22 px where the page has room.
"""
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
Y0 = 86
W, H = 1280, 628
BG = (0x28, 0x28, 0x28)
QLINK_FILE = os.path.join(ROOT, "qlinks.json")

TABS = ["OSC", "MIXER", "FILTER", "ENV / LFO", "STEP SEQ", "MOD", "FX", "PATCH", "MPE", "OPTIONS", "BROWSE"]
PAGE_IDS = ["osc", "mixer", "filter", "envlfo", "stepseq", "mod", "fx", "patch", "mpe", "options", "browse"]
SUB_OF = {10: 7, 8: 7, 9: 5}       # page -> the page whose function key it shares

PARAMS = json.load(open(os.path.join(ROOT, "params.json")))["params"]
P = {p["key"]: p for p in PARAMS}
FACTS = json.load(open(os.path.join(ROOT, "tools", "surge_facts.json")))


def options(key):
    return P[key]["options"]


# ---------------------------------------------------------------------------------------------------- control helpers
# Every control: {"tab", "kind", "key", ...geometry...}. Kinds:
#   slider  Valley slider: x, y (top-left of its background), k (Valley px -> page px), handle colour, label (or
#           labels_by: a per-option label strip drawn by panel_art, see LABEL_STRIPS), value text under it
#   knob    Valley's orange Rogan knob: cx, cy, s (diameter), label; detents=True for an option list (one frame each)
#   ckss    VCV's CKSS switch (an Off/On option): x, y, k
#   fader   BAZZLINE's mixer fader: x, y, s (scale of its 40 x 182 px box)
#   lit     BAZZLINE's lit key (an Off/On option): x, y, size
#   seg     option buttons: rects [(x, y, w, h)] one per option, texts, font size
#   button  a trigger: x, y, w, h, text, style (dark / orange / red)
#   popup   a field that opens the option list (mpc-vst-plugins popup): x, y, w, h
#   readout live text: x, y, w, h, size, colour, align
#   row     one row of a list (a text the MPC shows, lit while chosen, turned by a tap): x, y, w, h, size, first
#   goto    a button that opens a page of the same function key (no parameter): x, y, w, h, text, page, style
C = []


def add(tab, kind, key, **kw):
    d = {"tab": tab, "kind": kind, "key": key}
    d.update(kw)
    assert key in P, key
    C.append(d)
    return d


def slider(tab, key, x, y, k, label="", colour="orange", fs=17, value=True, **kw):
    return add(tab, "slider", key, x=x, y=y, k=k, label=label, colour=colour, fs=fs, value=value, **kw)


def knob(tab, key, cx, cy, s, label="", fs=17, detents=False, value=True, **kw):
    return add(tab, "knob", key, cx=cx, cy=cy, s=s, label=label, fs=fs, detents=detents, value=value, **kw)


def seg(tab, key, rects, texts=None, fs=15):
    texts = texts or options(key)
    assert len(rects) == len(options(key)) == len(texts), key
    return add(tab, "seg", key, rects=rects, texts=texts, fs=fs)


def grid(x, y, w, h, cols, n, gx=6, gy=6):
    return [(x + (i % cols) * (w + gx), y + (i // cols) * (h + gy), w, h) for i in range(n)]


def button(tab, key, x, y, w, h, text, style="dark", fs=16):
    return add(tab, "button", key, x=x, y=y, w=w, h=h, text=text, style=style, fs=fs)


def readout(tab, key, x, y, w, h, size=20, colour="fb9013", align="left"):
    return add(tab, "readout", key, x=x, y=y, w=w, h=h, size=size, colour=colour, align=align)


def rows(tab, key, x, y, w, h, cols, n, gap=4, size=24):
    """a list of n rows a column, down each column first (key_1, key_2 ...)"""
    for i in range(cols * n):
        add(tab, "row", "%s_%d" % (key, i + 1), x=x + i // n * (w + gap), y=y + i % n * (h + gap), w=w, h=h, size=size)


def popup(tab, key, x, y, w, h):
    return add(tab, "popup", key, x=x, y=y, w=w, h=h)


GOTO = []
PANES = []       # (page, key, x, y, w, h, enter): the list `key` with its rows, buttons and knob as one control, which takes the
                 # MPC's wheel once it is touched anywhere; pushing the wheel then presses the button `enter` (or None)
COVERS = []      # (page, switch parameter, x, y, w, h): dimmed while the switch is off; a tap there turns it on


def goto(tab, page, x, y, w, h, text, style="dark", fs=16):
    assert SUB_OF.get(tab, tab) == SUB_OF.get(page, page), "goto: %s and %s share no function key" % (TABS[tab], TABS[page])
    GOTO.append({"tab": tab, "kind": "goto", "page": page, "x": x, "y": y, "w": w, "h": h, "text": text, "style": style,
                 "fs": fs})


# Baked (static) artwork: frames with a title tab, sub-headers, text, LCD windows, lines.
ART = {t: [] for t in range(len(TABS))}


def frame(tab, x, y, w, h, title):
    ART[tab].append(("frame", x, y, w, h, title))


def header(tab, x, y, w, text):
    ART[tab].append(("header", x, y, w, text))


def text(tab, x, y, w, s, size=16, colour=(255, 255, 255), align="center"):
    ART[tab].append(("text", x, y, w, s, size, colour, align))


def lcd(tab, x, y, w, h):
    ART[tab].append(("lcd", x, y, w, h))


def line(tab, x, y, w, h, colour=(0x3e, 0x3e, 0x3e)):
    ART[tab].append(("line", x, y, w, h, colour))


# ---------------------------------------------------------------------------------------------------------- 0 OSC
T = 0
frame(T, 12, 26, 1256, 590, "OSCILLATORS")
line(T, 268, 52, 2, 540)
line(T, 946, 52, 2, 540)
header(T, 36, 50, 210, "OSC")
seg(T, "osc_sel", grid(36, 86, 66, 50, 3, 3), fs=26)
header(T, 36, 150, 210, "TYPE")
seg(T, "osc_type", grid(36, 186, 102, 36, 2, 12), fs=15)
add(T, "ckss", "osc_keytrack", x=62, y=466, k=3)
add(T, "ckss", "osc_retrig", x=168, y=466, k=3)
text(T, 26, 442, 120, "On", 14, (0xcf, 0xcf, 0xcf))
text(T, 132, 442, 120, "On", 14, (0xcf, 0xcf, 0xcf))
text(T, 26, 534, 120, "Keytrack", 18)
text(T, 132, 534, 120, "Retrigger", 18)
# the wavetable: name and folder, its picture, browsing
lcd(T, 292, 52, 636, 140)
readout(T, "wt_name", 304, 62, 410, 40, size=26)
readout(T, "wt_folder", 304, 106, 410, 28, size=22, colour="c97a1c")
add(T, "picture", "wt_pic", x=720, y=58, w=200, h=128)
button(T, "wt_prev", 292, 202, 58, 40, "<")
button(T, "wt_next", 356, 202, 58, 40, ">")
button(T, "wt_cat_prev", 420, 202, 120, 40, "< FOLDER", fs=15)
button(T, "wt_cat_next", 546, 202, 120, 40, "FOLDER >", fs=15)
button(T, "wt_rescan", 672, 202, 110, 40, "RESCAN", fs=15)
knob(T, "wt", 868, 222, 44, "", value=False)
text(T, 800, 248, 136, "TABLE", 13, (0xcf, 0xcf, 0xcf))
# the type's seven parameters (their names per type: LABEL_STRIPS)
for i in range(7):
    slider(T, "osc_p%d" % (i + 1), 300 + i * 90, 262, 2.85, labels_by="osc_type")
knob(T, "osc_pitch", 1106, 140, 130, "Pitch", fs=22)
knob(T, "osc_octave", 1106, 372, 96, "", detents=True, value=False)
for i, t in enumerate(options("osc_octave")):
    import math
    a = math.radians(-149.4 + i * 49.8)
    text(T, int(1106 + 70 * math.sin(a) - 22), int(372 - 70 * math.cos(a) - 11), 44, t, 16)
text(T, 1046, 448, 120, "Octave", 22)

# ---------------------------------------------------------------------------------------------------------- 1 MIXER
T = 1
frame(T, 12, 26, 896, 590, "MIXER")
frame(T, 924, 26, 344, 590, "SCENE")
CH = [("o1", "OSC 1"), ("o2", "OSC 2"), ("o3", "OSC 3"), ("r12", "RING 1x2"), ("r23", "RING 2x3"), ("noise", "NOISE"),
      ("pfg", "PRE-FILTER")]
for i, (k, name) in enumerate(CH):
    x0 = 30 + i * 124
    if i:
        line(T, x0 - 7, 52, 2, 546, (0x3a, 0x3a, 0x3a))
    text(T, x0, 50, 112, name, 16)
    add(T, "fader", "mix_%s" % k, x=x0 + 26, y=80, s=1.5, lcd=(x0 + 12, 362, 88, 32))
    if k == "pfg":
        text(T, x0, 412, 112, "GAIN", 15, (0xcf, 0xcf, 0xcf))
        continue
    add(T, "lit", "mute_%s" % k, x=x0 + 20, y=406, size=30)
    add(T, "lit", "solo_%s" % k, x=x0 + 62, y=406, size=30)
    text(T, x0 + 5, 440, 60, "MUTE", 13, (0xcf, 0xcf, 0xcf))
    text(T, x0 + 47, 440, 60, "SOLO", 13, (0xcf, 0xcf, 0xcf))
    text(T, x0, 474, 112, "ROUTE", 13, (0xcf, 0xcf, 0xcf))
    seg(T, "route_%s" % k, [(x0 + 2, 496, 32, 34), (x0 + 36, 496, 44, 34), (x0 + 82, 496, 32, 34)], fs=12)
header(T, 944, 50, 304, "FM ROUTING")
seg(T, "fm_routing", grid(944, 88, 150, 36, 2, 4), fs=15)
knob(T, "fm_depth", 990, 222, 70, "FM Depth", fs=15)
knob(T, "noise_color", 1096, 222, 70, "Noise Color", fs=15)
knob(T, "osc_drift", 1202, 222, 70, "Osc Drift", fs=15)
header(T, 944, 304, 304, "OUTPUT")
add(T, "fader", "sc_volume", x=962, y=334, s=1.32, lcd=None)
text(T, 930, 576, 120, "VOLUME", 15)
knob(T, "sc_pan", 1150, 384, 70, "Pan", fs=15)
knob(T, "sc_width", 1150, 500, 70, "Width", fs=15)

# ---------------------------------------------------------------------------------------------------------- 2 FILTER
T = 2
frame(T, 12, 26, 860, 116, "CONFIG")
frame(T, 888, 26, 380, 116, "WAVESHAPER")
frame(T, 12, 176, 470, 440, "FILTER 1")
frame(T, 498, 176, 284, 440, "BLOCK")
frame(T, 798, 176, 470, 440, "FILTER 2")
seg(T, "fb_config", grid(30, 62, 98, 56, 8, 8), fs=16)
popup(T, "ws_type", 906, 62, 214, 52)
knob(T, "ws_drive", 1196, 86, 58, "", value=False)
text(T, 1150, 118, 92, "DRIVE", 13, (0xcf, 0xcf, 0xcf))
for n, x0 in ((1, 12), (2, 798)):
    popup(T, "f%d_model" % n, x0 + 18, 202, 214, 52)
    knob(T, "f%d_sub" % n, x0 + 268, 228, 52, value_at=(x0 + 300, 220, 164, 32), value_size=26, value_align="left")
    text(T, x0 + 300, 201, 160, "SUBTYPE", 14, (0xcf, 0xcf, 0xcf), align="left")
    for i, (k, lab) in enumerate((("cutoff", "Cutoff"), ("res", "Resonance"), ("env", "FEG Amt"), ("ktrk", "Keytrack"))):
        slider(T, "f%d_%s" % (n, k), x0 + 32 + i * 110, 272, 2.75, lab)
add(T, "lit", "f2_linkres", x=818, y=572, size=30)
text(T, 852, 576, 150, "LINK RESONANCE", 13, align="left")
add(T, "lit", "f2_offset", x=1010, y=572, size=30)
text(T, 1044, 576, 220, "FILTER 2 OFFSET MODE", 13, align="left")
for i, (k, lab) in enumerate((("feedback", "Feedback"), ("f_balance", "Balance"), ("highpass", "Highpass"))):
    slider(T, k, 514 + i * 88, 272, 2.75, lab, colour="yellow", fs=16)

# ---------------------------------------------------------------------------------------------------------- 3 ENV / LFO
T = 3
frame(T, 12, 26, 616, 590, "ENVELOPES")
frame(T, 644, 26, 624, 590, "LFO")
for gi, (pre, title, col) in enumerate((("aeg", "AMP EG", "red"), ("feg", "FILTER EG", "yellow"))):
    x0 = 30 + gi * 298
    header(T, x0, 50, 284, title)
    for i, k in enumerate("adsr"):
        slider(T, "%s_%s" % (pre, k), x0 + 4 + i * 72, 98, 2.6, k.upper(), colour=col, fs=22)
    seg(T, "%s_mode" % pre, [(x0 + 6, 404, 134, 40), (x0 + 144, 404, 134, 40)], ["DIGITAL", "ANALOG"], fs=15)
    for i, (k, lab) in enumerate((("ash", "ATK SHAPE"), ("dsh", "DEC SHAPE"), ("rsh", "REL SHAPE"))):
        text(T, x0 + i * 96, 458, 92, lab, 12, (0xcf, 0xcf, 0xcf))
        knob(T, "%s_%s" % (pre, k), x0 + 46 + i * 96, 504, 50, "", detents=True, value=True)
seg(T, "lfo_sel", grid(660, 48, 94, 44, 6, 6, gx=5), fs=15)
seg(T, "lfo_shape", grid(660, 100, 113, 36, 5, 10, gy=4), fs=14)
for i, (k, lab) in enumerate((("lfo_rate", "Rate"), ("lfo_phase", "Phase"), ("lfo_amp", "Amplitude"),
                              ("lfo_deform", "Deform"))):
    knob(T, k, 712 + i * 144, 218, 70, lab, fs=16)
text(T, 660, 312, 90, "TRIGGER", 14, (0xcf, 0xcf, 0xcf), align="left")
seg(T, "lfo_trig", [(746, 304, 110, 36), (860, 304, 124, 36), (988, 304, 104, 36)], fs=14)
add(T, "lit", "lfo_uni", x=1108, y=307, size=30)
text(T, 1142, 312, 120, "UNIPOLAR", 14, align="left")
button(T, "lfopre_cat_prev", 660, 350, 96, 48, "< FOLDER", fs=15)
button(T, "lfopre_cat_next", 762, 350, 96, 48, "FOLDER >", fs=15)
button(T, "lfopre_prev", 864, 350, 56, 48, "<", fs=20)
button(T, "lfopre_next", 926, 350, 56, 48, ">", fs=20)
lcd(T, 990, 350, 264, 48)
readout(T, "lfopre_name", 1000, 351, 246, 46, size=26)
header(T, 660, 406, 590, "LFO EG")
for i, k in enumerate(("delay", "attack", "hold", "decay", "sustain", "release")):
    slider(T, "lfo_%s" % k, 674 + i * 98, 440, 1.42, k.capitalize(), fs=14)

# ---------------------------------------------------------------------------------------------------------- 4 STEP SEQ
T = 4
frame(T, 12, 26, 1256, 590, "STEP SEQUENCER")
text(T, 30, 54, 560, "The selected LFO plays these steps when its shape is Step Seq.", 15, (0xcf, 0xcf, 0xcf),
     align="left")
seg(T, "lfo_sel", grid(650, 50, 94, 40, 6, 6, gx=5), fs=14)
for i in range(16):
    slider(T, "seq_%d" % (i + 1), 34 + i * 74, 112, 2.6, str(i + 1), colour="orange", fs=18, bipolar=True)
knob(T, "seq_start", 480, 560, 50, "", value=True)
knob(T, "seq_end", 800, 560, 50, "", value=True)
text(T, 300, 552, 140, "LOOP START", 15, align="right")
text(T, 836, 552, 140, "LOOP END", 15, align="left")

# ---------------------------------------------------------------------------------------------------------- 5 MOD
T = 5
frame(T, 12, 26, 1256, 590, "MODULATION")
header(T, 30, 50, 240, "SCENE")
seg(T, "scene", [(30, 86, 110, 44), (146, 86, 110, 44)], fs=22)
header(T, 300, 50, 340, "ROUTING")
goto(T, 9, 1040, 60, 210, 64, "OPTIONS", style="orange", fs=24)
text(T, 660, 72, 366, "What Surge keeps in a control's", 17, (0xcf, 0xcf, 0xcf), align="right")
text(T, 660, 94, 366, "right-click menu: tempo sync, ranges, modes", 17, (0xcf, 0xcf, 0xcf), align="right")
knob(T, "mod_slot", 360, 120, 64, "", value=True)
text(T, 400, 92, 220, "Turn for the next routing; past the last: NEW", 13, (0xcf, 0xcf, 0xcf), align="left")
header(T, 30, 170, 1220, "SOURCE")
popup(T, "mod_src", 30, 206, 240, 50)
header(T, 30, 290, 1220, "TARGET")
lcd(T, 30, 326, 900, 70)
readout(T, "mod_target", 44, 334, 870, 54, size=28)
button(T, "mod_learn", 950, 326, 150, 70, "LEARN", style="orange", fs=24)
button(T, "mod_clear", 1110, 326, 140, 70, "CLEAR", style="red", fs=22)
readout(T, "mod_info", 30, 404, 900, 30, size=24, colour="cfcfcf")
header(T, 30, 446, 1220, "DEPTH")
knob(T, "mod_depth", 120, 530, 90, "", value=True)
text(T, 200, 500, 1000, "LEARN, then touch or turn a control on any page: it becomes the target of the routing "
     "shown (or of a NEW one from the source above).", 15, (0xcf, 0xcf, 0xcf), align="left")

# ---------------------------------------------------------------------------------------------------------- 6 FX
T = 6
frame(T, 12, 26, 452, 590, "FX SLOTS")
frame(T, 480, 26, 788, 590, "EFFECT")
for r, name in enumerate(("A INSERT", "B INSERT", "SEND", "GLOBAL")):
    text(T, 26, 72 + r * 86, 92, name, 15, (0xcf, 0xcf, 0xcf), align="left")
seg(T, "fx_sel", grid(120, 52, 78, 64, 4, 16, gx=6, gy=22), fs=22)
header(T, 28, 400, 420, "SENDS (SCENE)")
for i in range(4):
    knob(T, "send_%d" % (i + 1), 80 + i * 104, 462, 48, "Send %d" % (i + 1), fs=13, value=False)
header(T, 28, 508, 420, "RETURNS")
for i in range(4):
    knob(T, "ret_%d" % (i + 1), 80 + i * 104, 566, 48, "Return %d" % (i + 1), fs=13, value=False)
popup(T, "fx_model", 500, 54, 250, 58)
add(T, "lit", "fx_on", x=764, y=59, size=48)
text(T, 818, 74, 34, "ON", 17, align="left")
button(T, "fxpre_prev", 862, 54, 58, 58, "<", fs=22)
button(T, "fxpre_next", 928, 54, 58, 58, ">", fs=22)
lcd(T, 994, 54, 260, 58)
readout(T, "fxpre_name", 1006, 55, 240, 56, size=28)
for i in range(12):
    knob(T, "fx_p%d" % (i + 1), 560 + (i % 6) * 128, 196 + (i // 6) * 190, 80, "", labels_by="fx_model", value=True)
text(T, 500, 538, 200, "FX CHAIN", 14, (0xcf, 0xcf, 0xcf), align="left")
seg(T, "fx_bypass", grid(500, 562, 180, 40, 4, 4, gx=6), fs=14)

# ---------------------------------------------------------------------------------------------------------- 7 PATCH
T = 7
frame(T, 12, 26, 760, 590, "PATCH")
frame(T, 788, 26, 480, 590, "VOICE")
lcd(T, 30, 54, 556, 100)
readout(T, "patch_browse", 44, 60, 530, 56, size=36)
readout(T, "patch_cat", 44, 116, 530, 30, size=24, colour="c97a1c")
goto(T, 10, 598, 54, 156, 100, "BROWSE", style="orange", fs=34)
button(T, "patch_prev", 30, 161, 64, 50, "<", fs=20)
button(T, "patch_next", 100, 161, 64, 50, ">", fs=20)
button(T, "cat_prev", 176, 161, 110, 50, "< CAT", fs=15)
button(T, "cat_next", 292, 161, 110, 50, "CAT >", fs=15)
button(T, "patch_load", 462, 161, 100, 50, "LOAD", style="orange", fs=20)
button(T, "patch_save", 568, 161, 90, 50, "SAVE", fs=20)
add(T, "lit", "autoload", x=665, y=162, size=48)
text(T, 717, 168, 46, "AUTO", 15, (0xcf, 0xcf, 0xcf), align="left")
text(T, 717, 186, 46, "LOAD", 15, (0xcf, 0xcf, 0xcf), align="left")
knob(T, "patch", 432, 186, 48, "", value=False)
text(T, 30, 226, 120, "LOADED", 13, (0xcf, 0xcf, 0xcf), align="left")
readout(T, "patch_name", 100, 217, 650, 32, size=26, colour="ffffff")
header(T, 30, 262, 724, "MACROS")
for i in range(8):
    cx = 74 + i * 90
    knob(T, "macro_%d" % (i + 1), cx, 340, 66, "", value=True, value_dy=24)
    readout(T, "macro_%d_name" % (i + 1), cx - 45, 374, 90, 26, size=22, colour="ffffff", align="center")
header(T, 30, 420, 724, "MPE")
seg(T, "mpe", [(30, 460, 90, 56), (128, 460, 90, 56)], ["OFF", "ON"], fs=22)
knob(T, "mpe_bend", 286, 488, 70, "Bend Range", fs=15)
goto(T, 8, 360, 460, 170, 56, "MPE SETUP", style="orange", fs=22)
add(T, "lit", "mpe_only", x=552, y=458, size=48)
text(T, 608, 462, 150, "MPE PATCHES", 17, (0xff, 0xff, 0xff), align="left")
text(T, 608, 482, 150, "ONLY", 17, (0xff, 0xff, 0xff), align="left")
add(T, "lit", "hold_notes", x=552, y=524, size=48)
text(T, 608, 528, 150, "HELD NOTES", 17, (0xff, 0xff, 0xff), align="left")
text(T, 608, 548, 150, "STAY ON LOAD", 17, (0xff, 0xff, 0xff), align="left")
readout(T, "mpe_status", 30, 582, 724, 28, size=22, colour="c97a1c")
header(T, 806, 50, 120, "SCENE")
seg(T, "scene", [(806, 86, 60, 56), (872, 86, 60, 56)], fs=22)
header(T, 960, 50, 290, "SCENE MODE")
seg(T, "scene_mode", grid(960, 86, 142, 36, 2, 4), ["Single", "Key Split", "Dual", "Ch. Split"], fs=14)
header(T, 806, 168, 444, "PLAY MODE")
seg(T, "play_mode", grid(806, 204, 143, 36, 3, 6), fs=14)
for i, (k, lab) in enumerate((("poly_limit", "Poly Limit"), ("portamento", "Portamento"), ("bend_up", "Bend Up"))):
    knob(T, k, 872 + i * 156, 346, 74, lab, fs=15)
for i, (k, lab) in enumerate((("volume", "Volume"), ("bend_dn", "Bend Down"), ("split_key", "Split Point"))):
    knob(T, k, 872 + i * 156, 470, 74, lab, fs=15)
button(T, "panic", 1010, 562, 220, 48, "PANIC", style="red", fs=20)

# ---------------------------------------------------------------------------------------------------------- 8 MPE
# The MPC's standard MPE settings, named and grouped as on its own instruments (MPC plugin SDK docs/ui-guide.md, "MPE
# settings page"), with what is Surge's own: Slide's range.
T = 8
GREY = (0xcf, 0xcf, 0xcf)
goto(T, 7, 12, 8, 150, 56, "< BACK", fs=22)
text(T, 180, 22, 300, "MPE", 34, align="left")
readout(T, "mpe_status", 480, 12, 786, 48, size=30, colour="c97a1c", align="right")
frame(T, 12, 96, 1256, 268, "MIDI SETTINGS")
text(T, 36, 142, 200, "MPE On", 24, align="left")
seg(T, "mpe", [(180, 126, 110, 64), (298, 126, 110, 64)], ["OFF", "ON"], fs=24)
text(T, 836, 142, 170, "Param Lock", 24, align="right")
seg(T, "mpe_lock", [(1020, 126, 110, 64), (1138, 126, 110, 64)], ["OFF", "ON"], fs=24)
text(T, 36, 232, 140, "Zone", 24, align="left")
seg(T, "mpe_zone", [(180, 216, 220, 64), (408, 216, 220, 64)], ["LOWER ZONE", "UPPER ZONE"], fs=24)
text(T, 36, 300, 620, "Lower: master channel 1, notes from 2 up.", 22, GREY, align="left")
text(T, 36, 328, 620, "Upper: master channel 16, notes from 15 down.", 22, GREY, align="left")
knob(T, "mpe_channels", 790, 250, 88, "Channels", fs=22, vw=110, value_size=32)
knob(T, "mpe_bend", 1010, 250, 88, "Bend Range +/-", fs=22, vw=170, value_size=32)
frame(T, 12, 398, 1256, 218, "MPE PERFORMANCE")
text(T, 36, 446, 140, "Press", 24, align="left")
seg(T, "mpe_press_on", [(180, 430, 110, 64), (298, 430, 110, 64)], ["OFF", "ON"], fs=24)
text(T, 836, 446, 170, "Param Lock", 24, align="right")
seg(T, "mpe_perf_lock", [(1020, 430, 110, 64), (1138, 430, 110, 64)], ["OFF", "ON"], fs=24)
text(T, 36, 526, 140, "Slide", 24, align="left")
seg(T, "mpe_slide_on", [(180, 510, 110, 64), (298, 510, 110, 64)], ["OFF", "ON"], fs=24)
text(T, 430, 526, 190, "Slide moves", 24, align="right")
seg(T, "mpe_timbre", [(634, 510, 240, 64), (882, 510, 240, 64)], ["UP AND DOWN", "UP ONLY"], fs=24)
COVERS.append((T, "mpe", 12, 200, 1256, 418))      # all but MPE On and its Param Lock, as on the MPC's own MPE pages
text(T, 36, 584, 1210, "Param Lock keeps the settings beside it when a sound or project loads. The MPC turns it on when it sets MPE up.",
     22, GREY, align="left")

# ---------------------------------------------------------------------------------------------------------- 9 OPTIONS
T = 9
goto(T, 5, 12, 8, 150, 56, "< BACK", fs=22)
text(T, 180, 22, 1080, "OPTIONS", 34, align="left")
text(T, 400, 26, 866, "for the control you moved last on any page", 24, GREY, align="right")
frame(T, 12, 96, 1256, 130, "CONTROL")
button(T, "opt_prev", 30, 130, 80, 72, "<", fs=30)
button(T, "opt_next", 118, 130, 80, 72, ">", fs=30)
lcd(T, 214, 126, 1036, 80)
readout(T, "opt_name", 232, 130, 700, 72, size=44)
readout(T, "opt_value", 940, 130, 292, 72, size=38, colour="ffffff", align="right")
frame(T, 12, 260, 1256, 188, "SWITCHES")
for i, k in enumerate(("sync", "range", "abs", "on")):
    x0, y0 = (36, 660)[i % 2], (292, 368)[i // 2]
    readout(T, "opt_%s_name" % k, x0, y0, 340, 64, size=34, colour="ffffff")
    seg(T, "opt_%s" % k, [(x0 + 350, y0, 110, 64), (x0 + 468, y0, 110, 64)], ["OFF", "ON"], fs=24)
frame(T, 12, 482, 1256, 134, "MODE")
button(T, "opt_mode_prev", 30, 516, 80, 72, "<", fs=30)
button(T, "opt_mode_next", 118, 516, 80, 72, ">", fs=30)
lcd(T, 214, 512, 850, 80)
readout(T, "opt_mode_title", 232, 514, 700, 28, size=24, colour="c97a1c")
readout(T, "opt_mode_name", 232, 540, 814, 48, size=38)
knob(T, "opt_mode", 1160, 538, 76, "", vw=130, value_size=30)

# --------------------------------------------------------------------------------------------------------- 10 BROWSE
# Three lists: a collection, a folder in it, the patches in that. A tap on a row chooses it; a tap on a patch loads it
# (with Auto Load off, LOAD does). The knobs choose too, so that the Q-Links and the data wheel do.
T = 10
goto(T, 7, 12, 8, 150, 56, "< BACK", fs=22)
lcd(T, 176, 8, 826, 56)
readout(T, "patch_browse", 190, 10, 500, 52, size=32)
readout(T, "patch_cat", 696, 10, 294, 52, size=22, colour="c97a1c", align="right")
button(T, "patch_load", 1014, 8, 104, 56, "LOAD", style="orange", fs=22)
add(T, "lit", "autoload", x=1134, y=12, size=48)
text(T, 1190, 16, 80, "AUTO", 18, align="left")
text(T, 1190, 38, 80, "LOAD", 18, align="left")
for key, title, x, w, cols, rw in (("br_coll", "COLLECTION", 12, 290, 1, 270), ("br_cat", "FOLDER", 314, 250, 1, 230),
                                   ("br_patch", "PATCHES", 576, 692, 2, 334)):
    frame(T, x, 96, w, 524, title)
    PANES.append((T, key, x, 115, w, 502, "patch_load" if key == "br_patch" else None))
    rows(T, key, x + 10, 120, rw, 48, cols, 8)
    bw = 140 if cols > 1 else 70 if w > 270 else 58
    button(T, key + "_prev", x + 10, 552, bw, 56, "<", fs=28)
    button(T, key + "_next", x + w - 10 - bw, 552, bw, 56, ">", fs=28)
    if cols == 1:
        knob(T, key, x + 10 + bw + 32, 580, 48, "", value=False)
        readout(T, key + "_page", x + 10 + bw + 58, 556, w - 20 - 2 * bw - 60, 48, size=22, colour="ffffff", align="center")
    else:
        knob(T, key, x + 10 + bw + 40, 580, 48, "", value=False)
        readout(T, key + "_page", x + 10 + bw + 72, 556, w - 20 - 2 * bw - 80, 48, size=24, colour="ffffff", align="center")

# ---------------------------------------------------------------------------------------------------------- Q-Links
# The first order of each page's knobs (8 per Q-Link page); qlinks.json (the Q-Link Map) replaces it. "-": empty knob.
DEFAULT_QLINKS = {
    "osc": ["osc_p1", "osc_p2", "osc_p3", "osc_p4", "osc_p5", "osc_p6", "osc_p7", "osc_pitch",
            "wt", "osc_octave", "osc_type", "osc_sel", "osc_keytrack", "osc_retrig"],
    "mixer": ["mix_o1", "mix_o2", "mix_o3", "mix_noise", "mix_r12", "mix_r23", "mix_pfg", "sc_volume",
              "fm_depth", "noise_color", "osc_drift", "sc_pan", "sc_width", "fm_routing", "route_o1", "route_o2",
              "mute_o1", "mute_o2", "mute_o3", "mute_noise", "solo_o1", "solo_o2", "solo_o3", "solo_noise"],
    "filter": ["f1_cutoff", "f1_res", "f1_env", "f1_ktrk", "f2_cutoff", "f2_res", "f2_env", "f2_ktrk",
               "feedback", "f_balance", "highpass", "ws_drive", "f1_model", "f2_model", "ws_type", "fb_config",
               "f1_sub", "f2_sub"],
    "envlfo": ["aeg_a", "aeg_d", "aeg_s", "aeg_r", "feg_a", "feg_d", "feg_s", "feg_r",
               "lfo_rate", "lfo_phase", "lfo_amp", "lfo_deform", "lfo_shape", "lfo_sel", "lfo_trig", "lfo_uni",
               "lfo_delay", "lfo_attack", "lfo_hold", "lfo_decay", "lfo_sustain", "lfo_release", "aeg_mode",
               "feg_mode"],
    "stepseq": ["seq_%d" % (i + 1) for i in range(16)] + ["seq_start", "seq_end", "lfo_sel"],
    "mod": ["mod_depth", "mod_slot", "mod_src", "scene"],
    "fx": ["fx_p1", "fx_p2", "fx_p3", "fx_p4", "fx_p5", "fx_p6", "fx_p7", "fx_p8",
           "fx_p9", "fx_p10", "fx_p11", "fx_p12", "fx_model", "fx_sel", "fx_on", "fx_bypass",
           "send_1", "send_2", "send_3", "send_4", "ret_1", "ret_2", "ret_3", "ret_4"],
    "patch": ["macro_%d" % (i + 1) for i in range(8)] + ["patch", "volume", "poly_limit", "portamento", "bend_up",
                                                         "bend_dn", "play_mode", "scene", "scene_mode", "split_key", "mpe",
                                                         "mpe_bend", "autoload"],
    # knob column 1 as on the MPC's own MPE pages, then Press and Slide
    "mpe": ["mpe", "mpe_zone", "mpe_channels", "mpe_bend", "mpe_press_on", "mpe_slide_on", "mpe_timbre"],
    "options": ["opt_mode", "opt_sync", "opt_range", "opt_abs", "opt_on"],
    "browse": ["br_coll", "br_cat", "br_patch"],
}


def default_qlinks(tab):
    keys = DEFAULT_QLINKS[PAGE_IDS[tab]]
    have = set(c["key"] for c in controls(tab))
    for k in keys:
        assert k == "-" or k in have, "DEFAULT_QLINKS: %s is not on %s" % (k, TABS[tab])
    return list(keys)


def qlink_map_json():
    """qlinks.json as the Q-Link Map saves it (format "qlink-map 1"), from the present order of every page"""
    names = {}
    for c in C:
        names.setdefault(c["key"], P[c["key"]]["name"])
    out = {"plugin": "SurgeXXL", "format": "qlink-map 1", "pages": {}}
    for t, pid in enumerate(PAGE_IDS):
        order = qlink_order(t)
        out["pages"][pid] = {"name": TABS[t], "knobs": [
            {"n": i + 1, "qlinkPage": i // 8 + 1, "knob": i % 8 + 1, "key": None if k == "-" else k,
             "name": None if k == "-" else names[k]} for i, k in enumerate(order)]}
    return out


def controls(tab):
    return [c for c in C if c["tab"] == tab]


def qlink_order(tab):
    """the page's knob order (keys, "-" for an empty knob): qlinks.json, else the default"""
    allowed = set(c["key"] for c in controls(tab) if c["kind"] not in ("readout", "picture", "button", "row"))
    if os.path.exists(QLINK_FILE):
        data = json.load(open(QLINK_FILE))
        pg = data.get("pages", {}).get(PAGE_IDS[tab])
        if pg:
            slots = []
            for k in sorted(pg["knobs"], key=lambda k: k["n"]):
                while len(slots) < k["n"] - 1:
                    slots.append("-")
                key = k.get("key") or "-"
                if key != "-" and key not in allowed:
                    raise SystemExit("qlinks.json: %s is not a control of %s" % (key, TABS[tab]))
                if key != "-" and key in slots:
                    raise SystemExit("qlinks.json: %s is on two knobs of %s" % (key, TABS[tab]))
                slots.append(key)
            while slots and slots[-1] == "-":
                slots.pop()
            return slots
    return default_qlinks(tab)


def key_pages(tab):
    """the pages on the same function key, the one it opens first; each may have several Q-Link pages"""
    host = SUB_OF.get(tab, tab)
    return [host] + [t for t in sorted(SUB_OF) if SUB_OF[t] == host]


def key_place(tab):
    """(function key index, the place of the page's first Q-Link page on that key, how many the key has)"""
    pages = key_pages(tab)
    n = [len(qlink_pages(t)) for t in pages]
    return pages[0], sum(n[:pages.index(tab)]), sum(n)


def qlink_pages(tab):
    """the page's Q-Link pages: 8 knobs each (the Force's eight Q-Link knobs), as BAZZLINE; "-" keeps a knob empty"""
    order = qlink_order(tab)
    pages = [order[i:i + 8] for i in range(0, len(order), 8)]
    return [p for p in pages if any(k != "-" for k in p)] or [[]]


def qlink_names(tab):
    n = len(qlink_pages(tab))
    return [TABS[tab] if n == 1 else "%s %d" % (TABS[tab], i + 1) for i in range(n)]


# ---------------------------------------------------------------------------------------------------------- layout.conf
def touch_box(c):
    """the control's touch area on the page (x, y, w, h)"""
    k = c["kind"]
    if k == "slider":
        bw, bh = 22.8 * c["k"], 87.5 * c["k"]
        return (int(c["x"]), int(c["y"]), int(bw), int(bh))
    if k == "knob":
        s = c["s"]
        return (int(c["cx"] - s / 2), int(c["cy"] - s / 2), s, s)
    if k == "fader":
        return (c["x"], c["y"], int(40 * c["s"]), int(182 * c["s"]))
    if k == "ckss":
        return (c["x"], c["y"], int(14 * c["k"]), int(20.64 * c["k"]))
    if k == "lit":
        return (c["x"], c["y"], c["size"], c["size"])
    if k in ("button", "popup", "readout", "picture", "row"):
        return (c["x"], c["y"], c["w"], c["h"])
    raise SystemExit("touch_box: %s" % k)


def layout_lines():
    L = ["# SurgeXXL -- page layout (mpc-vst-plugins layout.conf syntax: tools/shadow_skin.py, docs/SKIN_STUDIO.md).",
         "# GENERATED by tools/panel.py from its pages and qlinks.json: edit those, then run `python3 tools/panel.py --write`.",
         "# tools/panel_art.py then draws every page and control. Coordinates are Force Shadow pixels (y 86..714).",
         "scale_names=1", "label_scale=1.0",
         "theme_bg=282828", "theme_panel=282828", "theme_line=ffffff", "theme_ink=ffffff", "theme_ink_dim=cfcfcf",
         "theme_ink_faint=6a6a6a", "theme_accent=f29a2e", "theme_accent_hi=ffffff", "theme_knob_face=1c1c1c",
         "theme_knob_ring=f29a2e", "theme_knob_dot=ffffff", "theme_bar=282828", "theme_seg_active=f29a2e",
         "theme_seg_inactive=1c1c1c", "theme_seg_active_tx=111111", "theme_btn_text=ffffff", "theme_tab_on=ffffff",
         "theme_tab_on_tx=111111", "theme_lcd=1c1c1c", "theme_box=1c1c1c", ""]
    for t, name in enumerate(TABS):
        L.append("[tab %s]" % name)
        for c in controls(t):
            k = c["kind"]
            if k == "picture":
                continue
            if k == "seg":
                xs = [r[0] for r in c["rects"]]
                ys = [r[1] for r in c["rects"]]
                x0, y0 = min(xs), min(ys)
                x1 = max(r[0] + r[2] for r in c["rects"])
                y1 = max(r[1] + r[3] for r in c["rects"])
                L.append('enum_h cx=%d cy=%d w=%d h=%d label="" key=%s' % ((x0 + x1) // 2, (y0 + y1) // 2 + Y0,
                                                                         x1 - x0, y1 - y0, c["key"]))
                continue
            x, y, w, h = touch_box(c)
            cx, cy = x + w // 2, y + h // 2 + Y0
            if k == "slider" or k == "fader":
                L.append('slider_v cx=%d cy=%d w=%d h=%d label="" key=%s ns=0 bw=%d' % (cx, cy, w, h, c["key"], w))
            elif k == "knob":
                L.append('knob cx=%d cy=%d r=%d label="" key=%s ns=0 bw=%d' % (cx, cy, max(8, w // 2), c["key"], w))
            elif k in ("ckss", "lit"):
                L.append('toggle cx=%d cy=%d label="" key=%s ns=0 bw=%d' % (cx, cy, c["key"], w))
            elif k == "button":
                L.append('button cx=%d cy=%d label="%s" key=%s' % (cx, cy, c["text"], c["key"]))
            elif k == "popup":
                L.append('popup cx=%d cy=%d w=%d h=%d key=%s' % (cx, cy, w, h, c["key"]))
            elif k == "row":                 # one line for the whole list, at its first row
                stem, i = c["key"].rsplit("_", 1)
                if i != "1":
                    continue
                g = [d for d in controls(t) if d["kind"] == "row" and d["key"].rsplit("_", 1)[0] == stem]
                xs = sorted({d["x"] for d in g})
                L.append('list x=%d y=%d w=%d th=%d gap=%d cols=%d rows=%d order=cols key=%s' % (
                    x, y + Y0, xs[-1] + w - x, h, g[1]["y"] - y - h, len(xs), len(g) // len(xs), stem))
            elif k == "readout":
                L.append('readout cx=%d cy=%d w=%d h=%d key=%s' % (cx, cy, w, h, c["key"]))
        for name_, keys in zip(qlink_names(t), qlink_pages(t)):
            L.append('qlinks "%s" = %s' % (name_, ",".join(keys)))
        L.append("")
    return L


def main():
    if "--qlinks-json" in sys.argv:       # write qlinks.json from the present order (first time, or to reset it)
        json.dump(qlink_map_json(), open(QLINK_FILE, "w"), indent=1)
        print("panel: qlinks.json written")
        return
    out = "\n".join(layout_lines()) + "\n"
    path = os.path.join(ROOT, "layout.conf")
    if "--check" in sys.argv:
        if not os.path.exists(path) or open(path).read() != out:
            raise SystemExit("layout.conf is stale: run python3 tools/panel.py --write")
        return
    open(path, "w").write(out)
    tabs = sum(len(qlink_pages(t)) for t in range(len(TABS)))
    assert tabs <= 32 and all(key_place(t)[2] <= 8 for t in range(len(TABS))), "the MPC takes 32 pages, 8 per key"
    print("panel: %d controls on %d pages (%d with their Q-Link pages) -> layout.conf" % (len(C), len(TABS), tabs))


if __name__ == "__main__":
    main()
